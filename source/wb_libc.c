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
 * MIT.
 */
#include <stdint.h>
#include <string.h>

#include "imports.h"
#include "util.h"

void b__ZdlPv(void *p);              /* bionic_cxx.c */
void b___cxa_pure_virtual(void);

static const DynLibFunction k_fmod_imports[] = {
    {"_ZdlPv", (uintptr_t)b__ZdlPv},
    {"__cxa_pure_virtual", (uintptr_t)b___cxa_pure_virtual},
};

const DynLibFunction *port_module_imports(const char *module, int *count) {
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
