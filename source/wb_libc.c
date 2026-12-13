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
 *   libMBExpMobile.so's fopen / fclose / fwrite & co.: a savegame (*.sav)
 *   opened for writing gets a 512 KB stdio buffer (newlib's is 1 KB: each KB
 *   one trip to the SD card; hardware 2026-12-12: 7-9 s a save), a buffer of
 *   the port's own in front of it for the game's one-value fwrites (below),
 *   and the CPU boost while it is open.
 * MIT.
 */
#include <stdarg.h>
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
size_t b_fwrite(const void *p, size_t sz, size_t n, void *fp);
int b_fputc(int c, void *fp);
int b_fputs(const char *s, void *fp);
int b_vfprintf(void *fp, const char *fmt, va_list ap);
int b_fflush(void *fp);
int b_fseek(void *fp, long off, int whence);
long b_ftell(void *fp);

/* Savegames. The game writes one value at a time, each its own fwrite
 * (rglOutput_binary_file_stream_auto_flush: an int is fwrite(&v, 4, 1)),
 * and newlib's fwrite takes the FILE's lock and walks its buffer code for
 * every one. Hardware 2026-12-13: on the map, leaving a town or a menu (an
 * autosave) stopped the game for 1.1-1.3 s, ~900 ms of it CPU on one
 * thread. A savegame open for writing gets a plain buffer of its own here
 * (memcpy, no lock: one thread writes a file), handed to the C library in
 * 1 MB pieces; every other call on that file (fseek, ftell, fflush,
 * fputs, fprintf, fclose) first hands over what is buffered, so the order
 * of the bytes never changes. Also the CPU boost while it is open, and a
 * [save] line with what it cost. */
#define SAVE_FILES 8
#define SAVE_BUF (1u << 20)
typedef struct {
  void *volatile f;
  uint8_t *buf;
  size_t n;
  uint64_t calls, bytes, t0;
  int err;
  char name[40];
} SaveW;
static SaveW g_sw[SAVE_FILES];
static volatile int g_sw_open;
static Mutex g_save_mx;

static int is_save(const char *path, const char *mode) {
  if (!path || !mode || !(strchr(mode, 'w') || strchr(mode, 'a') || strchr(mode, '+')))
    return 0;
  size_t n = strlen(path);
  return n > 4 && !strcasecmp(path + n - 4, ".sav");
}

static SaveW *save_of(void *f) {
  if (!g_sw_open || !f)
    return NULL;
  for (int i = 0; i < SAVE_FILES; i++)
    if (g_sw[i].f == f)
      return &g_sw[i];
  return NULL;
}

static void save_flush(SaveW *w) {
  if (!w->n)
    return;
  if (b_fwrite(w->buf, 1, w->n, w->f) != w->n)
    w->err = 1;
  w->n = 0;
}

static void *wb_fopen(const char *path, const char *mode) {
  const char *lang = wb_lang_redirect(path, mode);
  void *f = b_fopen(lang ? lang : path, mode);
  if (!f || !is_save(path, mode))
    return f;
  setvbuf((FILE *)f, NULL, _IOFBF, 512u << 10);
  uint8_t *buf = malloc(SAVE_BUF);
  if (!buf)
    return f; /* the stdio buffer alone, as before */
  mutexLock(&g_save_mx);
  SaveW *w = NULL;
  for (int i = 0; i < SAVE_FILES && !w; i++)
    if (!g_sw[i].f)
      w = &g_sw[i];
  if (w) {
    const char *b = strrchr(path, '/');
    b = b ? b + 1 : path;
    snprintf(w->name, sizeof w->name, "%s", b);
    w->buf = buf;
    w->n = 0;
    w->calls = w->bytes = 0;
    w->err = 0;
    w->t0 = armGetSystemTick();
    w->f = f;
    g_sw_open++;
    buf = NULL;
  }
  mutexUnlock(&g_save_mx);
  if (buf) { /* eight open at once: this one as before */
    free(buf);
    return f;
  }
  dcr_boost_hold(1);
  return f;
}

static int wb_fclose(void *f) {
  SaveW *w = save_of(f);
  if (!w)
    return b_fclose(f);
  save_flush(w);
  int r = b_fclose(f);
  uint64_t ms = armTicksToNs(armGetSystemTick() - w->t0) / 1000000ull;
  debugPrintf("[save] %s: %llu KB in %llu writes, open for %llu ms%s\n", w->name,
              (unsigned long long)(w->bytes >> 10), (unsigned long long)w->calls, (unsigned long long)ms,
              w->err || r ? " -- A WRITE FAILED" : "");
  mutexLock(&g_save_mx);
  free(w->buf);
  w->buf = NULL;
  w->f = NULL;
  int left = --g_sw_open;
  mutexUnlock(&g_save_mx);
  if (!left)
    dcr_boost_hold(0);
  return r;
}

static size_t wb_fwrite(const void *p, size_t sz, size_t n, void *f) {
  SaveW *w = save_of(f);
  if (!w)
    return b_fwrite(p, sz, n, f);
  size_t total = sz * n;
  if (!total)
    return 0;
  w->calls++;
  w->bytes += total;
  if (w->n + total > SAVE_BUF) {
    save_flush(w);
    if (total > SAVE_BUF / 2)
      return b_fwrite(p, sz, n, f);
  }
  memcpy(w->buf + w->n, p, total);
  w->n += total;
  return n;
}

static int wb_fputc(int c, void *f) {
  SaveW *w = save_of(f);
  if (!w)
    return b_fputc(c, f);
  w->calls++;
  w->bytes++;
  if (w->n + 1 > SAVE_BUF)
    save_flush(w);
  w->buf[w->n++] = (uint8_t)c;
  return (unsigned char)c;
}

static int wb_fputs(const char *str, void *f) {
  SaveW *w = save_of(f);
  if (w)
    save_flush(w);
  return b_fputs(str, f);
}

static int wb_fprintf(void *f, const char *fmt, ...) {
  SaveW *w = save_of(f);
  if (w)
    save_flush(w);
  va_list ap;
  va_start(ap, fmt);
  int r = b_vfprintf(f, fmt, ap);
  va_end(ap);
  return r;
}

static int wb_fflush(void *f) {
  if (!f) {
    for (int i = 0; i < SAVE_FILES; i++)
      if (g_sw[i].f)
        save_flush(&g_sw[i]);
  } else {
    SaveW *w = save_of(f);
    if (w)
      save_flush(w);
  }
  return b_fflush(f);
}

static int wb_fseek(void *f, long off, int whence) {
  SaveW *w = save_of(f);
  if (w)
    save_flush(w);
  return b_fseek(f, off, whence);
}

static long wb_ftell(void *f) {
  SaveW *w = save_of(f);
  if (w)
    save_flush(w);
  return b_ftell(f);
}

unsigned wb_eglSwapBuffers(void *dpy, void *surf); /* wb_gl.c */

static const DynLibFunction k_game_imports[] = {
    {"eglSwapBuffers", (uintptr_t)wb_eglSwapBuffers},
    {"malloc", (uintptr_t)wb_malloc},
    {"calloc", (uintptr_t)wb_calloc},
    {"realloc", (uintptr_t)wb_realloc},
    {"free", (uintptr_t)wb_free},
    {"fopen", (uintptr_t)wb_fopen},
    {"fclose", (uintptr_t)wb_fclose},
    {"fwrite", (uintptr_t)wb_fwrite},
    {"fputc", (uintptr_t)wb_fputc},
    {"putc", (uintptr_t)wb_fputc},
    {"fputs", (uintptr_t)wb_fputs},
    {"fprintf", (uintptr_t)wb_fprintf},
    {"fflush", (uintptr_t)wb_fflush},
    {"fseek", (uintptr_t)wb_fseek},
    {"ftell", (uintptr_t)wb_ftell},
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
