/* wb_gl.c -- the runtime's GL hooks (gl_layer.h): the game's shaders mended
 * on their way to Mesa, and the start-up CPU boost ended.
 *
 * Shaders. The game ships its GLSL run through glsl-optimizer
 * (GLShadersOptimized), which writes the point-light loop of the vertex
 * lighting (shared_vs.glsl: for (int j = 0; j < iLightPointCount; j++)) as
 *
 *     for (int j_10; j_10 < iLightPointCount; j_10++) {
 *
 * -- the counter never set. NVIDIA's Tegra driver happened to start it at 0;
 * nouveau starts it with whatever the register held, so with
 * iLightPointCount 0 a vertex can loop some two billion times. Hardware
 * 2026-12-11/12: the character screen's first lit mesh (112 vertices) kept
 * the GPU at 99% for minutes (gl_trace: program 84). Every for-loop counter
 * declared without a value is given 0 here.
 *
 * Render targets. After the name screen the game renders into a 256x256
 * GL_ALPHA texture (hardware 2026-12-12: framebuffer incomplete, 0x8CD6,
 * GL_INVALID_FRAMEBUFFER_OPERATION on every draw). NVIDIA's driver rendered
 * into alpha-only textures; in GLES (and Mesa) ALPHA, LUMINANCE and
 * LUMINANCE_ALPHA are not color-renderable. Such a texture is given RGBA
 * storage of the same size as it is attached (it is about to be drawn
 * over; sampling it still gives the drawn alpha in .a). Each attach is
 * checked, and an incomplete framebuffer logged with what is attached
 * (the first 16).
 *
 * Boost. The first picture starts the start-up boost's count and each
 * frame's dcr_boost_launch_tick ends it once the main menu is up or 90 s
 * have passed (RT_BOOST_LAUNCH_AFTER_PICTURE_MS, port_config.h). Without
 * these the boost -- and the GPU's 76.8 MHz minimum that comes with it --
 * stayed on for the whole session. MIT. */
#include <GLES2/gl2.h>
#include <ctype.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "dcr_boost.h"
#include "gl_layer.h"
#include "util.h"

#include "wb.h"

static void (*r_glShaderSource)(GLuint, GLsizei, const GLchar *const *, const GLint *);
static int g_loops_fixed, g_shaders_fixed;

static int ident_char(char c) { return isalnum((unsigned char)c) || c == '_'; }
static const char *skip_ws(const char *p) {
  while (*p && isspace((unsigned char)*p))
    p++;
  return p;
}

/* A copy of src with " = 0" (" = 0.0" for a float) after every for-loop
 * counter declared without a value: `for ( <type> <name> ;`. NULL when there
 * is none (or no memory). *count: how many. */
static char *fix_loop_counters(const char *src, int *count) {
  *count = 0;
  size_t len = strlen(src);
  char *out = NULL;
  size_t at = 0, from = 0;
  for (const char *p = src; (p = strstr(p, "for")) != NULL; p += 3) {
    if (p > src && ident_char(p[-1]))
      continue;
    const char *q = skip_ws(p + 3);
    if (*q != '(')
      continue;
    q = skip_ws(q + 1);
    const char *type = q;
    while (ident_char(*q))
      q++;
    size_t type_len = (size_t)(q - type);
    if (!type_len || !isspace((unsigned char)*q))
      continue;
    q = skip_ws(q);
    const char *name = q;
    while (ident_char(*q))
      q++;
    if (q == name)
      continue;
    const char *semi = skip_ws(q);
    if (*semi != ';')
      continue;
    const char *init = (type_len == 5 && !strncmp(type, "float", 5)) ? " = 0.0" : " = 0";
    if (!out) {
      out = malloc(len + 1 + 8 * 64);
      if (!out)
        return NULL;
    }
    size_t piece = (size_t)(q - (src + from));
    if (at + piece + 8 > len + 8 * 64) /* more than 64 of them: leave the rest */
      break;
    memcpy(out + at, src + from, piece);
    at += piece;
    memcpy(out + at, init, strlen(init));
    at += strlen(init);
    from = (size_t)(q - src);
    (*count)++;
  }
  if (!out)
    return NULL;
  memcpy(out + at, src + from, len - from);
  out[at + len - from] = 0;
  return out;
}

static void w_glShaderSource(GLuint sh, GLsizei n, const GLchar *const *str, const GLint *lens) {
  wb_video_poll();
  size_t total = 0;
  for (GLsizei i = 0; i < n; i++)
    if (str[i])
      total += lens && lens[i] >= 0 ? (size_t)lens[i] : strlen(str[i]);
  char *src = malloc(total + 1);
  if (!src) {
    r_glShaderSource(sh, n, str, lens);
    return;
  }
  size_t at = 0;
  for (GLsizei i = 0; i < n; i++) {
    if (!str[i])
      continue;
    size_t l = lens && lens[i] >= 0 ? (size_t)lens[i] : strlen(str[i]);
    memcpy(src + at, str[i], l);
    at += l;
  }
  src[at] = 0;

  int fixed = 0;
  char *mended = fix_loop_counters(src, &fixed);
  const char *use = mended ? mended : src;
  if (fixed) {
    g_loops_fixed += fixed;
    if (++g_shaders_fixed <= 8)
      debugPrintf("[gl] shader %u: %d loop counter(s) declared without a value, given 0\n", (unsigned)sh,
                  fixed);
    else if (g_shaders_fixed == 9)
      debugPrintf("[gl] (more shaders with such loops: not listed)\n");
  }
  wb_gltrace_note_source(sh, use);
  r_glShaderSource(sh, 1, &use, NULL);
  free(mended);
  free(src);
}

/* ------------------------------------------------------- render targets */
#define FB_COLOR0 0x8CE0
#define FB_DEPTH 0x8D00
#define FB_STENCIL 0x8D20
#define FB_OBJ_TYPE 0x8CD0
#define FB_OBJ_NAME 0x8CD1
#define FB_COMPLETE 0x8CD5
#define TEX_W 0x1000
#define TEX_H 0x1001
#define TEX_FMT 0x1003
#define RB_W 0x8D42
#define RB_H 0x8D43
#define RB_FMT 0x8D44
#define FB_BINDING 0x8CA6
#define RB_BINDING 0x8CA7

static void (*r_glFramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint);
static void (*r_glFramebufferRenderbuffer)(GLenum, GLenum, GLenum, GLuint);
static GLenum (*q_status)(GLenum);
static void (*q_attach)(GLenum, GLenum, GLenum, GLint *);
static void (*q_tex_level)(GLenum, GLint, GLenum, GLint *);
static void (*q_rb)(GLenum, GLenum, GLint *);
static void (*q_int)(GLenum, GLint *);
static void (*q_bind_tex)(GLenum, GLuint);
static void (*q_bind_rb)(GLenum, GLuint);
static int g_fb_reports;

static void describe_attachment(const char *what, GLenum point) {
  GLint type = 0, name = 0;
  q_attach(GL_FRAMEBUFFER, point, FB_OBJ_TYPE, &type);
  if (!type) {
    debugPrintf("[gl]   %s: nothing\n", what);
    return;
  }
  q_attach(GL_FRAMEBUFFER, point, FB_OBJ_NAME, &name);
  GLint w = -1, h = -1, fmt = 0, old = 0;
  if (type == GL_TEXTURE && q_tex_level) {
    q_int(GL_TEXTURE_BINDING_2D, &old);
    q_bind_tex(GL_TEXTURE_2D, (GLuint)name);
    q_tex_level(GL_TEXTURE_2D, 0, TEX_W, &w);
    q_tex_level(GL_TEXTURE_2D, 0, TEX_H, &h);
    q_tex_level(GL_TEXTURE_2D, 0, TEX_FMT, &fmt);
    q_bind_tex(GL_TEXTURE_2D, (GLuint)old);
  } else if (type == GL_RENDERBUFFER) {
    q_int(RB_BINDING, &old);
    q_bind_rb(GL_RENDERBUFFER, (GLuint)name);
    q_rb(GL_RENDERBUFFER, RB_W, &w);
    q_rb(GL_RENDERBUFFER, RB_H, &h);
    q_rb(GL_RENDERBUFFER, RB_FMT, &fmt);
    q_bind_rb(GL_RENDERBUFFER, (GLuint)old);
  }
  debugPrintf("[gl]   %s: %s %d, %dx%d, format 0x%x\n", what, type == GL_TEXTURE ? "texture" : "renderbuffer",
              (int)name, (int)w, (int)h, (unsigned)fmt);
}

static void check_fb(const char *after, void *from) {
  if (g_fb_reports >= 16 || !q_status || !q_attach || !q_int)
    return;
  GLint fb = 0;
  q_int(FB_BINDING, &fb);
  if (!fb)
    return;
  GLenum st = q_status(GL_FRAMEBUFFER);
  if (st == FB_COMPLETE)
    return;
  g_fb_reports++;
  debugPrintf("[gl] framebuffer %d incomplete (0x%x) after %s (from libMBExpMobile.so+0x%x):\n", (int)fb,
              (unsigned)st, after, (unsigned)((uintptr_t)from - (uintptr_t)wb_game_base()));
  describe_attachment("color", FB_COLOR0);
  describe_attachment("depth", FB_DEPTH);
  describe_attachment("stencil", FB_STENCIL);
  log_flush_ring();
}

static void fb_queries(void) {
  static int done;
  if (done)
    return;
  done = 1;
  q_status = (void *)dcr_gl_lookup("glCheckFramebufferStatus");
  q_attach = (void *)dcr_gl_lookup("glGetFramebufferAttachmentParameteriv");
  q_tex_level = (void *)dcr_gl_lookup("glGetTexLevelParameteriv");
  q_rb = (void *)dcr_gl_lookup("glGetRenderbufferParameteriv");
  q_int = (void *)dcr_gl_lookup("glGetIntegerv");
  q_bind_tex = (void *)dcr_gl_lookup("glBindTexture");
  q_bind_rb = (void *)dcr_gl_lookup("glBindRenderbuffer");
}

static void (*q_tex_image)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *);
static int g_retyped;

/* An alpha/luminance texture about to be a color target: RGBA storage. */
static void make_renderable(GLenum tt, GLuint tex, GLint lvl) {
  if (tt != GL_TEXTURE_2D || !tex || !q_tex_level || !q_int || !q_bind_tex)
    return;
  if (!q_tex_image)
    q_tex_image = (void *)dcr_gl_lookup("glTexImage2D");
  if (!q_tex_image)
    return;
  GLint old = 0, w = 0, h = 0, fmt = 0;
  q_int(GL_TEXTURE_BINDING_2D, &old);
  q_bind_tex(GL_TEXTURE_2D, tex);
  q_tex_level(GL_TEXTURE_2D, lvl, TEX_FMT, &fmt);
  if (fmt == GL_ALPHA || fmt == GL_LUMINANCE || fmt == GL_LUMINANCE_ALPHA || fmt == 0x803C /* ALPHA8 */ ||
      fmt == 0x8040 /* LUMINANCE8 */ || fmt == 0x8045 /* LUMINANCE8_ALPHA8 */) {
    q_tex_level(GL_TEXTURE_2D, lvl, TEX_W, &w);
    q_tex_level(GL_TEXTURE_2D, lvl, TEX_H, &h);
    if (w > 0 && h > 0) {
      q_tex_image(GL_TEXTURE_2D, lvl, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
      if (g_retyped++ < 8)
        debugPrintf("[gl] texture %u (%dx%d, format 0x%x) is a render target: given RGBA storage\n",
                    (unsigned)tex, (int)w, (int)h, (unsigned)fmt);
    }
  }
  q_bind_tex(GL_TEXTURE_2D, (GLuint)old);
}

static void w_glFramebufferTexture2D(GLenum t, GLenum a, GLenum tt, GLuint tex, GLint lvl) {
  fb_queries();
  if (a == FB_COLOR0)
    make_renderable(tt, tex, lvl);
  r_glFramebufferTexture2D(t, a, tt, tex, lvl);
  check_fb("a texture attached", __builtin_return_address(0));
}

static void w_glFramebufferRenderbuffer(GLenum t, GLenum a, GLenum rt, GLuint rb) {
  r_glFramebufferRenderbuffer(t, a, rt, rb);
  fb_queries();
  check_fb("a renderbuffer attached", __builtin_return_address(0));
}

/* The intro video plays between the game's GL calls while it starts
 * (wb_video.c): these are the calls its GL thread makes then. Each goes on
 * to what gl_trace makes of it (the function itself when that is off). */
static void (*v_glCompileShader)(GLuint);
static void (*v_glLinkProgram)(GLuint);
static void (*v_glTexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *);
static void (*v_glCompressedTexImage2D)(GLenum, GLint, GLenum, GLsizei, GLsizei, GLint, GLsizei, const void *);
static void (*v_glBufferData)(GLenum, GLsizeiptr, const void *, GLenum);
static void (*v_glGenerateMipmap)(GLenum);

static void w_glCompileShader(GLuint s) {
  wb_video_poll();
  v_glCompileShader(s);
}
static void w_glLinkProgram(GLuint p) {
  wb_video_poll();
  v_glLinkProgram(p);
}
static void w_glTexImage2D(GLenum t, GLint l, GLint ifmt, GLsizei w, GLsizei h, GLint b, GLenum f, GLenum ty,
                           const void *d) {
  wb_video_poll();
  v_glTexImage2D(t, l, ifmt, w, h, b, f, ty, d);
}
static void w_glCompressedTexImage2D(GLenum t, GLint l, GLenum ifmt, GLsizei w, GLsizei h, GLint b, GLsizei n,
                                     const void *d) {
  wb_video_poll();
  v_glCompressedTexImage2D(t, l, ifmt, w, h, b, n, d);
}
static void w_glBufferData(GLenum t, GLsizeiptr n, const void *d, GLenum u) {
  wb_video_poll();
  v_glBufferData(t, n, d, u);
}
static void w_glGenerateMipmap(GLenum t) {
  wb_video_poll();
  v_glGenerateMipmap(t);
}

/* ------------------------------------------------ swaps with nothing new
 * Now and then the game calls eglSwapBuffers for a frame in which it drew
 * nothing to the screen (its directx thread runs a frame of render-target
 * work only). On the Tegra that showed the last picture again; here the
 * window has three buffers, and the one that comes up holds the picture of
 * three frames before. Hardware 2026-12-13 (videos, riding on a
 * battlefield): a frame identical to the one three before it, between two
 * new ones -- the view jumping back for an instant. So the screen's draws
 * are counted (glDrawArrays / glDrawElements / glClear while framebuffer 0
 * is bound), and a swap after none is not made: the last picture stays up,
 * as on the Tegra. */
static void (*s_glBindFramebuffer)(GLenum, GLuint);
static void (*s_glDrawArrays)(GLenum, GLint, GLsizei);
static void (*s_glDrawElements)(GLenum, GLsizei, GLenum, const void *);
static void (*s_glClear)(GLbitfield);
static GLuint g_fb_bound;
static unsigned g_screen_draws;
static unsigned long g_swaps_skipped, g_swaps;

static void w2_glBindFramebuffer(GLenum t, GLuint fb) {
  if (t == GL_FRAMEBUFFER)
    g_fb_bound = fb;
  s_glBindFramebuffer(t, fb);
}
static void w2_glDrawArrays(GLenum m, GLint first, GLsizei n) {
  if (!g_fb_bound)
    g_screen_draws++;
  s_glDrawArrays(m, first, n);
}
static void w2_glDrawElements(GLenum m, GLsizei n, GLenum t, const void *idx) {
  if (!g_fb_bound)
    g_screen_draws++;
  s_glDrawElements(m, n, t, idx);
}
static void w2_glClear(GLbitfield mask) {
  if (!g_fb_bound)
    g_screen_draws++;
  s_glClear(mask);
}

unsigned b_eglSwapBuffers(void *dpy, void *surf); /* gl_mesa.c */

/* libMBExpMobile.so's eglSwapBuffers (wb_libc.c). */
unsigned wb_eglSwapBuffers(void *dpy, void *surf) {
  g_swaps++;
  if (!g_screen_draws && s_glDrawElements && !wb_video_busy()) {
    if (++g_swaps_skipped <= 8 || g_swaps_skipped % 100 == 0)
      debugPrintf("[gl] swap %lu: nothing drawn to the screen since the last one -- not presented "
                  "(%lu so far)\n", g_swaps, g_swaps_skipped);
    return 1;
  }
  g_screen_draws = 0;
  return b_eglSwapBuffers(dpy, surf);
}

static uintptr_t screen_wrap(const char *name, uintptr_t real) {
#define SW(fn)                                                                                                         \
  if (!strcmp(name, #fn)) {                                                                                            \
    uintptr_t next = wb_gltrace_wrap(name, real);                                                                      \
    s_##fn = (void *)(next ? next : real);                                                                             \
    return (uintptr_t)w2_##fn;                                                                                         \
  }
  SW(glBindFramebuffer)
  SW(glDrawArrays)
  SW(glDrawElements)
  SW(glClear)
#undef SW
  return 0;
}

static uintptr_t video_wrap(const char *name, uintptr_t real) {
#define VW(fn)                                                                                                         \
  if (!strcmp(name, #fn)) {                                                                                            \
    uintptr_t next = wb_gltrace_wrap(name, real);                                                                      \
    if (!next)                                                                                                         \
      next = real;                                                                                                     \
    v_##fn = (void *)next;                                                                                             \
    return (uintptr_t)w_##fn;                                                                                          \
  }
  VW(glCompileShader)
  VW(glLinkProgram)
  VW(glTexImage2D)
  VW(glCompressedTexImage2D)
  VW(glBufferData)
  VW(glGenerateMipmap)
#undef VW
  return 0;
}

uintptr_t port_gl_wrap(const char *name, uintptr_t real) {
  if (real && !strcmp(name, "glShaderSource")) {
    r_glShaderSource = (void *)real;
    return (uintptr_t)w_glShaderSource;
  }
  if (real && !strcmp(name, "glFramebufferTexture2D")) {
    r_glFramebufferTexture2D = (void *)real;
    return (uintptr_t)w_glFramebufferTexture2D;
  }
  if (real && !strcmp(name, "glFramebufferRenderbuffer")) {
    r_glFramebufferRenderbuffer = (void *)real;
    return (uintptr_t)w_glFramebufferRenderbuffer;
  }
  if (real && !strncmp(name, "gl", 2)) {
    uintptr_t v = video_wrap(name, real);
    if (v)
      return v;
    v = screen_wrap(name, real);
    if (v)
      return v;
  }
  return wb_gltrace_wrap(name, real);
}

void port_gl_before_swap(void) {
  wb_video_at_swap();
  wb_gltrace_before_swap();
}

/* Frame pacing, for the log: how many of the screen's 16.7 ms refreshes
 * each frame took, counted over 20 s. An FPS counter's average hides a
 * lone long frame (one of 50 ms among 33 ms ones: still "30"), which the eye
 * sees as the game slowing down for a moment; this shows them, in the 20 s
 * where some frame missed its refresh. Loading screens' long frames are left
 * out (over 250 ms). */
static void pace(void) {
  static uint64_t prev, since;
  static uint32_t n[5], longest_us;
  uint64_t now = armGetSystemTick(), f = armGetSystemTickFreq();
  if (!since)
    since = now;
  if (prev) {
    uint64_t us = (now - prev) * 1000000ull / f;
    if (us < 250000) {
      unsigned r = (unsigned)((us + 8333) / 16667); /* refreshes, rounded */
      n[r < 1 ? 1 : r > 4 ? 4 : r]++;
      if (us > longest_us)
        longest_us = (uint32_t)us;
    } else {
      n[0]++;
    }
  }
  prev = now;
  if (now - since >= 20 * f) {
    uint32_t all = n[1] + n[2] + n[3] + n[4];
    /* only when some frame missed its refresh: 2+ at 60 fps, 3+ at 30 */
    uint32_t late = g_wb_cfg.fps_limit == 60 ? n[2] + n[3] + n[4] : n[3] + n[4];
    if (all && late)
      debugPrintf("[pace] 20 s, %u frames (%u fps): 1 refresh %u, 2: %u, 3: %u, 4+: %u; longest %u ms%s\n",
                  all, all / 20, n[1], n[2], n[3], n[4], longest_us / 1000,
                  n[0] ? " (and loading frames)" : "");
    memset(n, 0, sizeof n);
    longest_us = 0;
    since = now;
  }
}

void port_gl_after_swap(uint32_t frame) {
  if (frame == 1)
    dcr_boost_first_picture();
  dcr_boost_launch_tick();
  pace();
  wb_saltynx_frame();
  wb_gltrace_after_swap(frame);
}
