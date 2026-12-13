/* wb_libc.c -- the imports of libMBExpMobile.so / libfmodex.so that the
 * android32 runtime has no shim for (gen_imports.py finds them by their b_
 * names).
 *
 *   alarm          curl's DNS timeout: no SIGALRM here, nothing is pending.
 *   chown          the SD card has no owners: success.
 *   eglGetConfigs  the game lists the configs and picks one by its
 *                  attributes; the runtime has eglChooseConfig, which with
 *                  "any window config for GLES 2" gives the same list
 *                  (Mesa: every config; the null renderer: its one).
 *   libfmodex.so's _ZdlPv and __cxa_pure_virtual: it loads first, and the
 *   game, which exports both, is not mapped yet, so they would be left
 *   unbound (hardware: "6 unresolved imports", calls that would fault): the
 *   runtime's C++ shims, for that module only.
 *   libMBExpMobile.so's malloc / calloc / realloc / free: the C library's,
 *   counted (the bytes the game holds), with a failed one logged (size and
 *   caller) before the game's operator new throws std::bad_alloc. Hardware
 *   2026-12-12: abort at the start-region choice with 980 MB of the 1 GB
 *   heap in use -- a 32-bit process gets no more (its heap region). Mesa's
 *   GPU buffers come from the same heap, so wb_mem_report splits the use
 *   into the game's own and the rest.
 *   libMBExpMobile.so's fopen / fclose: a savegame (*.sav) opened for
 *   writing gets a 512 KB buffer (newlib's is 1 KB: each KB one trip to the
 *   SD card) and the CPU boost while it is open. Hardware 2026-12-12: every
 *   save (leaving a castle, the camp menu) stopped the game for 7-9 s.
 * MIT.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <stdio.h>
#include <strings.h>
#include <switch.h>
#include <unistd.h>

#include "dcr_boost.h"

#include "imports.h"
#include "util.h"

#include "wb.h"

void b__ZdlPv(void *p);              /* bionic_cxx.c */
void b___cxa_pure_virtual(void);

static const DynLibFunction k_fmod_imports[] = {
    {"_ZdlPv", (uintptr_t)b__ZdlPv},
    {"__cxa_pure_virtual", (uintptr_t)b___cxa_pure_virtual},
};

static int g_alloc_fails;
static volatile int64_t g_game_bytes, g_game_peak;

static void count(void *p, int sign) {
  if (!p)
    return;
  int64_t n = (int64_t)malloc_usable_size(p) * sign;
  int64_t now = __atomic_add_fetch(&g_game_bytes, n, __ATOMIC_RELAXED);
  if (now > g_game_peak)
    g_game_peak = now;
}

/* The UI thread, now and then: the game's own allocations and how far the
 * heap has grown. No mallinfo() here: it walks newlib's free lists under
 * the malloc lock, 100+ ms on this heap, and every thread of the game that
 * allocates meanwhile waits. Hardware 2026-12-13: a hitch of 120 ms every
 * 20 s, and -- the old check only moved its 20 s clock when the number
 * changed -- with the use steady, a mallinfo() on every pass of the UI loop:
 * a core at 90+% and the game crawling until the use moved again.
 * Only a failed allocation still asks mallinfo() (alloc_failed). */
void wb_mem_report(int force) {
  static uint64_t last;
  static unsigned last_game, last_top;
  uint64_t now = armTicksToNs(armGetSystemTick());
  if (!force && now < last + 60000000000ull)
    return;
  last = now;
  extern char *fake_heap_start;
  char *brk = (char *)sbrk(0);
  unsigned top = brk != (char *)-1 && brk > fake_heap_start ? (unsigned)((brk - fake_heap_start) >> 20) : 0;
  unsigned game = (unsigned)(g_game_bytes >> 20), peak = (unsigned)(g_game_peak >> 20);
  if (!force && game == last_game && top == last_top)
    return;
  last_game = game;
  last_top = top;
  debugPrintf("[mem] the game's own allocations %u MB (peak %u); the heap has grown to %u MB "
              "(the rest: GPU buffers, Mesa, runtime, FMOD, free blocks)\n",
              game, peak, top);
}

static void alloc_failed(const char *fn, size_t n, size_t m, void *from) {
  if (g_alloc_fails++ >= 16)
    return;
  struct mallinfo mi = mallinfo();
  debugPrintf("[mem] %s(%u%s%s) failed, from %p (libMBExpMobile.so+0x%x); heap in use %u MB, free %u MB\n", fn,
              (unsigned)n, m ? ", " : "", m ? "..." : "", from,
              (unsigned)((uintptr_t)from - (uintptr_t)wb_game_base()), (unsigned)(mi.uordblks >> 20),
              (unsigned)(mi.fordblks >> 20));
  if (m)
    debugPrintf("[mem]   (second argument %u)\n", (unsigned)m);
  wb_mem_report(1);
  log_flush_ring();
}

static void *wb_malloc(size_t n) {
  void *p = malloc(n);
  count(p, 1);
  if (!p && n)
    alloc_failed("malloc", n, 0, __builtin_return_address(0));
  return p;
}

static void *wb_calloc(size_t n, size_t m) {
  void *p = calloc(n, m);
  count(p, 1);
  if (!p && n && m)
    alloc_failed("calloc", n, m, __builtin_return_address(0));
  return p;
}

static void *wb_realloc(void *old, size_t n) {
  int64_t was = old ? (int64_t)malloc_usable_size(old) : 0;
  void *p = realloc(old, n);
  if (p || !n) {
    __atomic_add_fetch(&g_game_bytes, -was, __ATOMIC_RELAXED);
    count(p, 1);
  }
  if (!p && n)
    alloc_failed("realloc", n, 0, __builtin_return_address(0));
  return p;
}

static void wb_free(void *p) {
  count(p, -1);
  free(p);
}

void *b_fopen(const char *path, const char *mode);
int b_fclose(void *fp);

#define SAVE_FILES 8
#define SAVE_BUF (512u << 10)
static void *volatile g_save_files[SAVE_FILES];
static Mutex g_save_mx;

static int is_save(const char *path, const char *mode) {
  if (!path || !mode || !(strchr(mode, 'w') || strchr(mode, 'a') || strchr(mode, '+')))
    return 0;
  size_t n = strlen(path);
  return n > 4 && !strcasecmp(path + n - 4, ".sav");
}

static void *wb_fopen(const char *path, const char *mode) {
  const char *lang = wb_lang_redirect(path, mode);
  void *f = b_fopen(lang ? lang : path, mode);
  if (!f || !is_save(path, mode))
    return f;
  setvbuf((FILE *)f, NULL, _IOFBF, SAVE_BUF);
  mutexLock(&g_save_mx);
  for (int i = 0; i < SAVE_FILES; i++)
    if (!g_save_files[i]) {
      g_save_files[i] = f;
      break;
    }
  mutexUnlock(&g_save_mx);
  dcr_boost_hold(1);
  return f;
}

static int wb_fclose(void *f) {
  int open_left = 0, was_save = 0;
  mutexLock(&g_save_mx);
  for (int i = 0; i < SAVE_FILES; i++) {
    if (f && g_save_files[i] == f) {
      g_save_files[i] = NULL;
      was_save = 1;
    } else if (g_save_files[i]) {
      open_left = 1;
    }
  }
  mutexUnlock(&g_save_mx);
  int r = b_fclose(f);
  if (was_save && !open_left)
    dcr_boost_hold(0);
  return r;
}

static const DynLibFunction k_game_imports[] = {
    {"malloc", (uintptr_t)wb_malloc},
    {"calloc", (uintptr_t)wb_calloc},
    {"realloc", (uintptr_t)wb_realloc},
    {"free", (uintptr_t)wb_free},
    {"fopen", (uintptr_t)wb_fopen},
    {"fclose", (uintptr_t)wb_fclose},
};

const DynLibFunction *port_module_imports(const char *module, int *count) {
  if (module && !strcmp(module, "libMBExpMobile.so")) {
    *count = (int)(sizeof k_game_imports / sizeof k_game_imports[0]);
    return k_game_imports;
  }
  if (module && !strcmp(module, "libfmodex.so")) {
    *count = (int)(sizeof k_fmod_imports / sizeof k_fmod_imports[0]);
    return k_fmod_imports;
  }
  *count = 0;
  return NULL;
}

typedef int32_t EGLint;
typedef uint32_t EGLBoolean;
#define EGL_SURFACE_TYPE    0x3033
#define EGL_NONE            0x3038
#define EGL_RENDERABLE_TYPE 0x3040
#define EGL_WINDOW_BIT      0x0004
#define EGL_OPENGL_ES2_BIT  0x0004

/* The runtime's (gl_mesa.c / gl_null.c). */
EGLBoolean b_eglChooseConfig(void *dpy, const EGLint *attrs, void **configs, EGLint cap, EGLint *num);

unsigned b_alarm(unsigned seconds) {
  (void)seconds;
  return 0;
}

int b_chown(const char *path, int owner, int group) {
  (void)path, (void)owner, (void)group;
  return 0;
}

EGLBoolean b_eglGetConfigs(void *dpy, void **configs, EGLint cap, EGLint *num) {
  static const EGLint attrs[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
                                 EGL_NONE};
  EGLint n = 0;
  /* configs NULL: only the count was asked for */
  EGLBoolean r = b_eglChooseConfig(dpy, attrs, configs, configs ? cap : 0, &n);
  if (num)
    *num = n;
  debugPrintf("[egl] eglGetConfigs -> %d, %d config(s)\n", r, n);
  return r;
}
