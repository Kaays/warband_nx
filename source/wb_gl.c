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

uintptr_t port_gl_wrap(const char *name, uintptr_t real) {
  if (real && !strcmp(name, "glShaderSource")) {
    r_glShaderSource = (void *)real;
    return (uintptr_t)w_glShaderSource;
  }
  return wb_gltrace_wrap(name, real);
}

void port_gl_before_swap(void) { wb_gltrace_before_swap(); }

void port_gl_after_swap(uint32_t frame) {
  if (frame == 1)
    dcr_boost_first_picture();
  dcr_boost_launch_tick();
  wb_gltrace_after_swap(frame);
}
