/* wb_gltrace.c -- [debug] gl_trace: what the GPU was given when a frame
 * stalls. Off by default (no wrapper is installed at all).
 *
 * Hardware runs 1 and 2 (2026-12-11): after the character's background
 * questions, eglSwapBuffers waited 42 s, then 122 s, in nouveau's
 * pushbuf_submit -> nvFenceWait -- the GPU itself had not finished the work
 * it was given, with no GL error -- and the process later ended at the banner
 * screen without a crash report. So, for the GL thread:
 *
 *   frames: every draw of the last two frames is kept (program, framebuffer,
 *           mode, count, the highest index, the vertices its buffers hold);
 *           a swap that takes over a second dumps them.
 *   draws:  as frames, and glFinish after every draw, clear and mipmap
 *           build: one that takes over 100 ms is logged at once, with its
 *           program's shaders saved to gltrace/prog-N.txt. Slow to play.
 *
 * Both log at once (and write the log out) a draw whose indices reach past
 * the vertices its buffers hold (once per program), or with an absurd count.
 * A call that never comes back (run 3: a glFinish after a draw, 100+ s) is
 * reported from the UI thread (wb_gltrace_poll) once it has taken 3 s: the
 * GL thread cannot report what it is stuck in. MIT. */
#include <GLES2/gl2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <switch.h>

#include "dcr_path.h"
#include "dcr_time.h"
#include "gl_layer.h"
#include "util.h"

#include "wb.h"

#define SLOW_SWAP_NS 1000000000ull /* frames: a swap over 1 s */
#define SLOW_OP_NS 100000000ull    /* draws: one call over 100 ms */
#define FRAME_OPS 768              /* kept per frame */
#define MAX_OBJ 4096               /* buffer, shader and program ids tracked */
#define MAX_ATTRIBS 16
#define REPORTS 32                 /* immediate reports, at most */
#define STUCK_NS 3000000000ull     /* the UI thread reports a call this old */

enum { OP_ELEMENTS = 1, OP_ARRAYS, OP_CLEAR, OP_MIPMAP };

typedef struct {
  uint8_t op, mode;
  uint16_t type;
  uint32_t prog, fbo, count, first, maxidx, verts;
  uint32_t us; /* draws mode: GPU+CPU time of the call */
} Op;

typedef struct {
  Op ops[FRAME_OPS];
  uint32_t n, dropped, frame;
} FrameLog;

typedef struct {
  int set;
  GLuint buf; /* ARRAY_BUFFER bound at glVertexAttribPointer; 0: client memory */
  GLint size;
  GLenum type;
  GLsizei stride;
  uintptr_t off;
} Attrib;

typedef struct {
  GLuint sh[4];
  int nsh;
  int attr_known;
  uint32_t attr_mask; /* the locations the program reads */
  int dumped;
  int overrun_told; /* "reaching past the vertices" reported */
} Prog;

static int g_mode; /* 0 off, 1 frames, 2 draws */
static FrameLog g_log[2];
static int g_cur;
static uint64_t g_swap_t0;
static int g_reports = REPORTS;
/* What the GL thread is inside, for the UI thread: a call's start (draws
 * mode), the swap's start; 0 when neither. */
static volatile uint64_t g_busy_since, g_swap_since;
static Op g_busy_op;
static int g_stuck_told, g_swap_told;

static GLuint g_array_buf, g_elem_buf, g_prog, g_fbo;
static uint32_t g_buf_size[MAX_OBJ];
static uint8_t *g_elem_shadow[MAX_OBJ]; /* ELEMENT_ARRAY_BUFFER contents */
static char *g_src[MAX_OBJ];           /* shader sources */
static GLenum g_sh_type[MAX_OBJ];
static Prog g_progs[MAX_OBJ];
static Attrib g_attr[MAX_ATTRIBS];

static void (*r_glDrawElements)(GLenum, GLsizei, GLenum, const void *);
static void (*r_glDrawArrays)(GLenum, GLint, GLsizei);
static void (*r_glUseProgram)(GLuint);
static void (*r_glShaderSource)(GLuint, GLsizei, const GLchar *const *, const GLint *);
static void (*r_glAttachShader)(GLuint, GLuint);
static void (*r_glLinkProgram)(GLuint);
static void (*r_glBindBuffer)(GLenum, GLuint);
static void (*r_glBufferData)(GLenum, GLsizeiptr, const void *, GLenum);
static void (*r_glDeleteBuffers)(GLsizei, const GLuint *);
static void (*r_glVertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void *);
static void (*r_glBindFramebuffer)(GLenum, GLuint);
static void (*r_glClear)(GLbitfield);
static void (*r_glGenerateMipmap)(GLenum);
static GLint (*r_glGetUniformLocation)(GLuint, const GLchar *);
static void (*r_glUniform1i)(GLint, GLint);
static void (*r_glUniform1iv)(GLint, GLsizei, const GLint *);

/* Integer uniforms, by (program, location): their names and the values last
 * set. The game's vertex lighting loops over `iLightPointCount` (shared_vs
 * .glsl): an absurd count there keeps the GPU busy for minutes. */
#define UNI_SLOTS 4096
typedef struct {
  GLuint prog;
  GLint loc;
  char name[40];
  int8_t n;    /* values known */
  uint8_t told;
  GLint v[4];
} Uni;
static Uni g_uni[UNI_SLOTS];

static Uni *uni_slot(GLuint prog, GLint loc, int create) {
  if (!prog || loc < 0)
    return NULL;
  uint32_t h = ((uint32_t)prog * 2654435761u ^ (uint32_t)loc * 40503u) & (UNI_SLOTS - 1);
  for (int i = 0; i < UNI_SLOTS; i++, h = (h + 1) & (UNI_SLOTS - 1)) {
    Uni *u = &g_uni[h];
    if (u->prog == prog && u->loc == loc)
      return u;
    if (!u->prog) {
      if (!create)
        return NULL;
      u->prog = prog;
      u->loc = loc;
      return u;
    }
  }
  return NULL;
}

static int ok_id(GLuint id) { return id > 0 && id < MAX_OBJ; }

/* ------------------------------------------------------------- reporting */
static const char *op_name(int op) {
  switch (op) {
  case OP_ELEMENTS: return "elements";
  case OP_ARRAYS: return "arrays";
  case OP_CLEAR: return "clear";
  case OP_MIPMAP: return "mipmap";
  }
  return "?";
}

static void dump_prog(GLuint prog) {
  if (!ok_id(prog) || g_progs[prog].dumped)
    return;
  g_progs[prog].dumped = 1;
  char path[320];
  snprintf(path, sizeof path, "%s/gltrace", dcr_game_root());
  mkdir(path, 0777);
  snprintf(path, sizeof path, "%s/gltrace/prog-%u.txt", dcr_game_root(), (unsigned)prog);
  FILE *f = fopen(path, "w");
  if (!f)
    return;
  Prog *p = &g_progs[prog];
  fprintf(f, "program %u, attribute locations read 0x%x\n", (unsigned)prog, (unsigned)p->attr_mask);
  for (int i = 0; i < p->nsh; i++) {
    GLuint s = p->sh[i];
    fprintf(f, "\n===== shader %u (%s) =====\n%s\n", (unsigned)s,
            ok_id(s) && g_sh_type[s] == GL_FRAGMENT_SHADER ? "fragment" : "vertex",
            ok_id(s) && g_src[s] ? g_src[s] : "(source not seen)");
  }
  fclose(f);
  debugPrintf("[gltrace] program %u's shaders saved to gltrace/prog-%u.txt\n", (unsigned)prog,
              (unsigned)prog);
}

static void print_op(const char *tag, const Op *o) {
  if (o->op == OP_ELEMENTS || o->op == OP_ARRAYS)
    debugPrintf("[gltrace] %s%s prog %u fbo %u mode %u count %u %s %u max index %u, buffers hold %u%s",
                tag, op_name(o->op), (unsigned)o->prog, (unsigned)o->fbo, o->mode, (unsigned)o->count,
                o->op == OP_ARRAYS ? "first" : "type", o->op == OP_ARRAYS ? (unsigned)o->first : o->type,
                (unsigned)o->maxidx, (unsigned)o->verts, o->us ? "" : "\n");
  else
    debugPrintf("[gltrace] %s%s fbo %u arg 0x%x%s", tag, op_name(o->op), (unsigned)o->fbo,
                (unsigned)o->first, o->us ? "" : "\n");
  if (o->us)
    debugPrintf(" -- %u.%03u ms\n", (unsigned)(o->us / 1000), (unsigned)(o->us % 1000));
}

static void print_attribs(GLuint prog) {
  if (!ok_id(prog))
    return;
  for (int i = 0; i < MAX_ATTRIBS; i++) {
    Attrib *a = &g_attr[i];
    if (!(g_progs[prog].attr_mask & (1u << i)))
      continue;
    if (!a->set)
      debugPrintf("[gltrace]     attribute %d: never given a pointer\n", i);
    else if (!a->buf)
      debugPrintf("[gltrace]     attribute %d: client memory %p, %d x 0x%x, stride %d\n", i, (void *)a->off,
                  (int)a->size, (unsigned)a->type, (int)a->stride);
    else
      debugPrintf("[gltrace]     attribute %d: buffer %u (%u bytes), offset %u, %d x 0x%x, stride %d\n", i,
                  (unsigned)a->buf, ok_id(a->buf) ? (unsigned)g_buf_size[a->buf] : 0u, (unsigned)a->off,
                  (int)a->size, (unsigned)a->type, (int)a->stride);
  }
}

static void print_int_uniforms(GLuint prog) {
  for (int i = 0; i < UNI_SLOTS; i++) {
    Uni *u = &g_uni[i];
    if (u->prog != prog || !u->n || !u->name[0] || !strncmp(u->name, "tex", 3))
      continue;
    debugPrintf("[gltrace]     int uniform %s = %d", u->name, (int)u->v[0]);
    for (int k = 1; k < u->n; k++)
      debugPrintf(", %d", (int)u->v[k]);
    debugPrintf("\n");
  }
}

static void dump_frame(const FrameLog *l, const char *which) {
  debugPrintf("[gltrace] %s frame %u: %u calls%s\n", which, (unsigned)l->frame, (unsigned)(l->n + l->dropped),
              l->dropped ? " (the last ones not kept)" : "");
  /* Consecutive calls alike are one line. */
  for (uint32_t i = 0; i < l->n;) {
    uint32_t j = i + 1;
    while (j < l->n && l->ops[j].op == l->ops[i].op && l->ops[j].prog == l->ops[i].prog &&
           l->ops[j].fbo == l->ops[i].fbo && l->ops[j].count == l->ops[i].count)
      j++;
    char tag[24];
    if (j - i > 1)
      snprintf(tag, sizeof tag, "#%u x%u ", (unsigned)i, (unsigned)(j - i));
    else
      snprintf(tag, sizeof tag, "#%u ", (unsigned)i);
    print_op(tag, &l->ops[i]);
    i = j;
  }
}

/* ------------------------------------------------------------ the checks */
static uint32_t type_bytes(GLenum t) {
  switch (t) {
  case GL_BYTE: case GL_UNSIGNED_BYTE: return 1;
  case GL_SHORT: case GL_UNSIGNED_SHORT: case 0x8D61 /* HALF_FLOAT_OES */: return 2;
  default: return 4;
  }
}

static void learn_attribs(GLuint prog) {
  Prog *p = &g_progs[prog];
  p->attr_known = 1;
  p->attr_mask = 0;
  GLint n = 0;
  glGetProgramiv(prog, GL_ACTIVE_ATTRIBUTES, &n);
  for (GLint i = 0; i < n && i < 32; i++) {
    char name[96];
    GLint size;
    GLenum type;
    glGetActiveAttrib(prog, (GLuint)i, sizeof name, NULL, &size, &type, name);
    GLint loc = glGetAttribLocation(prog, name);
    if (loc >= 0 && loc < MAX_ATTRIBS)
      p->attr_mask |= 1u << loc;
  }
}

/* The vertices every attribute the program reads can supply from its
 * buffer: the smallest. ~0u when none is in a buffer (client memory). */
static uint32_t verts_available(void) {
  uint32_t best = ~0u;
  if (!ok_id(g_prog))
    return best;
  Prog *p = &g_progs[g_prog];
  if (!p->attr_known)
    learn_attribs(g_prog);
  for (int i = 0; i < MAX_ATTRIBS; i++) {
    Attrib *a = &g_attr[i];
    if (!(p->attr_mask & (1u << i)) || !a->set || !ok_id(a->buf))
      continue;
    uint32_t elem = (uint32_t)a->size * type_bytes(a->type);
    uint32_t stride = a->stride ? (uint32_t)a->stride : elem;
    uint32_t size = g_buf_size[a->buf];
    uint32_t v = size < a->off + elem ? 0 : (uint32_t)((size - a->off - elem) / stride + 1);
    if (v < best)
      best = v;
  }
  return best;
}

static uint32_t max_index(GLsizei count, GLenum type, const void *idx) {
  const uint8_t *base;
  if (g_elem_buf) {
    if (!ok_id(g_elem_buf) || !g_elem_shadow[g_elem_buf])
      return ~0u;
    uintptr_t off = (uintptr_t)idx;
    if (off + (uint64_t)count * type_bytes(type) > g_buf_size[g_elem_buf])
      return 0xFFFFFFFEu; /* the indices run past the buffer */
    base = g_elem_shadow[g_elem_buf] + off;
  } else {
    if (!idx)
      return ~0u;
    base = idx;
  }
  uint32_t m = 0;
  if (type == GL_UNSIGNED_BYTE)
    for (GLsizei i = 0; i < count; i++)
      m = base[i] > m ? base[i] : m;
  else if (type == GL_UNSIGNED_SHORT)
    for (GLsizei i = 0; i < count; i++) {
      uint16_t v;
      memcpy(&v, base + 2 * i, 2);
      m = v > m ? v : m;
    }
  else
    for (GLsizei i = 0; i < count; i++) {
      uint32_t v;
      memcpy(&v, base + 4 * i, 4);
      m = v > m ? v : m;
    }
  return m;
}

static Op *new_op(int op) {
  FrameLog *l = &g_log[g_cur];
  static Op spare;
  Op *o = l->n < FRAME_OPS ? &l->ops[l->n++] : (l->dropped++, &spare);
  memset(o, 0, sizeof *o);
  o->op = (uint8_t)op;
  o->prog = g_prog;
  o->fbo = g_fbo;
  return o;
}

static void report(const char *why, const Op *o, void *from) {
  if (g_reports <= 0)
    return;
  g_reports--;
  debugPrintf("[gltrace] %s (frame %u, from %p):\n", why, (unsigned)g_log[g_cur].frame, from);
  print_op("  ", o);
  dump_prog(o->prog);
  log_flush_ring();
}

static void check_draw(Op *o, void *from) {
  if (o->count > 3000000u) {
    report("a draw with an absurd count", o, from);
  } else if (o->maxidx != ~0u && o->verts != ~0u && o->maxidx >= o->verts && ok_id(o->prog) &&
             !g_progs[o->prog].overrun_told && g_reports > 0) {
    g_progs[o->prog].overrun_told = 1;
    report("a draw reaching past the vertices its buffers hold", o, from);
    print_attribs(o->prog);
    print_int_uniforms(o->prog);
    log_flush_ring();
  }
}

/* draws mode: the call, then glFinish; slow ones are reported. */
static uint64_t g_t0;
static void timed_begin(const Op *o) {
  if (g_mode != 2)
    return;
  g_busy_op = *o;
  g_t0 = dcr_run_ns();
  g_busy_since = g_t0;
}
static void timed_end(Op *o, void *from) {
  if (g_mode != 2)
    return;
  glFinish();
  g_busy_since = 0;
  uint64_t ns = dcr_run_ns() - g_t0;
  uint64_t us = ns / 1000;
  o->us = us ? (uint32_t)(us > 0xFFFFFFFFu ? 0xFFFFFFFFu : us) : 1;
  if (ns > SLOW_OP_NS)
    report("a slow GPU call", o, from);
}

/* --------------------------------------------------------------- wrappers */
static void w_glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *idx) {
  Op *o = new_op(OP_ELEMENTS);
  o->mode = (uint8_t)mode;
  o->type = (uint16_t)type;
  o->count = (uint32_t)count;
  o->first = (uint32_t)(uintptr_t)idx;
  o->maxidx = count > 0 ? max_index(count, type, idx) : 0;
  o->verts = verts_available();
  check_draw(o, __builtin_return_address(0));
  timed_begin(o);
  r_glDrawElements(mode, count, type, idx);
  timed_end(o, __builtin_return_address(0));
}

static void w_glDrawArrays(GLenum mode, GLint first, GLsizei count) {
  Op *o = new_op(OP_ARRAYS);
  o->mode = (uint8_t)mode;
  o->count = (uint32_t)count;
  o->first = (uint32_t)first;
  o->maxidx = count > 0 ? (uint32_t)(first + count - 1) : 0;
  o->verts = verts_available();
  check_draw(o, __builtin_return_address(0));
  timed_begin(o);
  r_glDrawArrays(mode, first, count);
  timed_end(o, __builtin_return_address(0));
}

static void w_glClear(GLbitfield m) {
  Op *o = new_op(OP_CLEAR);
  o->first = m;
  timed_begin(o);
  r_glClear(m);
  timed_end(o, __builtin_return_address(0));
}

static void w_glGenerateMipmap(GLenum t) {
  Op *o = new_op(OP_MIPMAP);
  GLint tex = 0;
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex);
  o->first = (uint32_t)tex;
  timed_begin(o);
  r_glGenerateMipmap(t);
  timed_end(o, __builtin_return_address(0));
}

static void w_glUseProgram(GLuint p) {
  g_prog = p;
  r_glUseProgram(p);
}

static void w_glShaderSource(GLuint sh, GLsizei n, const GLchar *const *str, const GLint *len) {
  r_glShaderSource(sh, n, str, len);
  if (!ok_id(sh))
    return;
  size_t total = 0;
  for (GLsizei i = 0; i < n; i++)
    total += str[i] ? (len && len[i] >= 0 ? (size_t)len[i] : strlen(str[i])) : 0;
  char *s = malloc(total + 1);
  if (!s)
    return;
  size_t at = 0;
  for (GLsizei i = 0; i < n; i++) {
    if (!str[i])
      continue;
    size_t l = len && len[i] >= 0 ? (size_t)len[i] : strlen(str[i]);
    memcpy(s + at, str[i], l);
    at += l;
  }
  s[at] = 0;
  free(g_src[sh]);
  g_src[sh] = s;
  GLint t = 0;
  glGetShaderiv(sh, GL_SHADER_TYPE, &t);
  g_sh_type[sh] = (GLenum)t;
}

static void w_glAttachShader(GLuint p, GLuint sh) {
  r_glAttachShader(p, sh);
  if (ok_id(p) && g_progs[p].nsh < 4)
    g_progs[p].sh[g_progs[p].nsh++] = sh;
}

static void w_glLinkProgram(GLuint p) {
  r_glLinkProgram(p);
  if (ok_id(p))
    g_progs[p].attr_known = 0;
}

static void w_glBindBuffer(GLenum t, GLuint b) {
  if (t == GL_ARRAY_BUFFER)
    g_array_buf = b;
  else if (t == GL_ELEMENT_ARRAY_BUFFER)
    g_elem_buf = b;
  r_glBindBuffer(t, b);
}

static void w_glBufferData(GLenum t, GLsizeiptr size, const void *data, GLenum usage) {
  r_glBufferData(t, size, data, usage);
  GLuint b = t == GL_ARRAY_BUFFER ? g_array_buf : t == GL_ELEMENT_ARRAY_BUFFER ? g_elem_buf : 0;
  if (!ok_id(b))
    return;
  g_buf_size[b] = (uint32_t)size;
  if (t == GL_ELEMENT_ARRAY_BUFFER) {
    uint8_t *copy = realloc(g_elem_shadow[b], size > 0 ? (size_t)size : 1);
    if (copy && data && size > 0)
      memcpy(copy, data, (size_t)size);
    else if (copy && size > 0)
      memset(copy, 0, (size_t)size);
    g_elem_shadow[b] = copy;
  }
}

static void w_glDeleteBuffers(GLsizei n, const GLuint *b) {
  for (GLsizei i = 0; i < n; i++)
    if (ok_id(b[i])) {
      free(g_elem_shadow[b[i]]);
      g_elem_shadow[b[i]] = NULL;
      g_buf_size[b[i]] = 0;
      if (g_array_buf == b[i])
        g_array_buf = 0;
      if (g_elem_buf == b[i])
        g_elem_buf = 0;
    }
  r_glDeleteBuffers(n, b);
}

static void w_glVertexAttribPointer(GLuint i, GLint size, GLenum type, GLboolean norm, GLsizei stride,
                                    const void *ptr) {
  if (i < MAX_ATTRIBS)
    g_attr[i] = (Attrib){1, g_array_buf, size, type, stride, (uintptr_t)ptr};
  r_glVertexAttribPointer(i, size, type, norm, stride, ptr);
}

static void w_glBindFramebuffer(GLenum t, GLuint f) {
  g_fbo = f;
  r_glBindFramebuffer(t, f);
}

static GLint w_glGetUniformLocation(GLuint p, const GLchar *name) {
  GLint loc = r_glGetUniformLocation(p, name);
  Uni *u = uni_slot(p, loc, 1);
  if (u && name && !u->name[0]) {
    strncpy(u->name, name, sizeof u->name - 1);
    u->name[sizeof u->name - 1] = 0;
  }
  return loc;
}

static void uni_set(GLint loc, GLsizei n, const GLint *v, void *from) {
  Uni *u = uni_slot(g_prog, loc, 1);
  if (!u)
    return;
  u->n = (int8_t)(n < 4 ? n : 4);
  for (int k = 0; k < u->n; k++)
    u->v[k] = v[k];
  for (int k = 0; k < u->n; k++)
    if ((v[k] < 0 || v[k] > 64) && !u->told && g_reports > 0) {
      u->told = 1;
      g_reports--;
      debugPrintf("[gltrace] program %u's int uniform %s (location %d) set to %d (from %p)\n", (unsigned)g_prog,
                  u->name[0] ? u->name : "?", (int)loc, (int)v[k], from);
      dump_prog(g_prog);
      log_flush_ring();
      break;
    }
}

static void w_glUniform1i(GLint loc, GLint v) {
  uni_set(loc, 1, &v, __builtin_return_address(0));
  r_glUniform1i(loc, v);
}

static void w_glUniform1iv(GLint loc, GLsizei n, const GLint *v) {
  if (v && n > 0)
    uni_set(loc, n, v, __builtin_return_address(0));
  r_glUniform1iv(loc, n, v);
}

/* ------------------------------------------------------ runtime callbacks */
uintptr_t port_gl_wrap(const char *name, uintptr_t real) {
  g_mode = g_wb_cfg.gl_trace;
  if (!g_mode || !real)
    return 0;
#define W(fn)                  \
  if (!strcmp(name, #fn)) {    \
    r_##fn = (void *)real;     \
    return (uintptr_t)w_##fn;  \
  }
  W(glDrawElements) W(glDrawArrays) W(glUseProgram) W(glShaderSource) W(glAttachShader)
  W(glLinkProgram) W(glBindBuffer) W(glBufferData) W(glDeleteBuffers) W(glVertexAttribPointer)
  W(glBindFramebuffer) W(glClear) W(glGenerateMipmap) W(glGetUniformLocation) W(glUniform1i)
  W(glUniform1iv)
#undef W
  return 0;
}

/* wb_gl.c, around eglSwapBuffers. */
void wb_gltrace_before_swap(void) {
  if (g_mode) {
    g_swap_told = 0;
    g_swap_t0 = dcr_run_ns();
    g_swap_since = g_swap_t0;
  }
}

void wb_gltrace_after_swap(uint32_t frame) {
  if (!g_mode)
    return;
  g_swap_since = 0;
  uint64_t ns = dcr_run_ns() - g_swap_t0;
  if (ns > SLOW_SWAP_NS) {
    debugPrintf("[gltrace] frame %u: the swap took %llu ms%s\n", (unsigned)frame,
                (unsigned long long)(ns / 1000000), g_swap_told ? " (listed above)" : "; what the GPU was given:");
    if (!g_swap_told) {
      dump_frame(&g_log[g_cur ^ 1], "previous");
      dump_frame(&g_log[g_cur], "this");
      FrameLog *l = &g_log[g_cur];
      for (uint32_t i = 0; i < l->n; i++)
        dump_prog(l->ops[i].prog);
    }
    log_flush_ring();
  }
  g_cur ^= 1;
  g_log[g_cur].n = 0;
  g_log[g_cur].dropped = 0;
  g_log[g_cur].frame = frame + 1;
}

/* The UI thread, every pass: a GL call or swap stuck for 3 s is reported
 * from here (the GL thread is waiting for the GPU, so what it was given
 * stays put while it is read). */
void wb_gltrace_poll(void) {
  if (!g_mode)
    return;
  uint64_t now = dcr_run_ns();
  uint64_t busy = g_busy_since, swap = g_swap_since;
  if (busy && now > busy + STUCK_NS && !g_stuck_told) {
    g_stuck_told = 1;
    Op o = g_busy_op;
    debugPrintf("[gltrace] the GL thread has waited %llu ms for the GPU to finish this call (frame %u):\n",
                (unsigned long long)((now - busy) / 1000000), (unsigned)g_log[g_cur].frame);
    print_op("  ", &o);
    print_attribs(o.prog);
    print_int_uniforms(o.prog);
    dump_prog(o.prog);
    dump_frame(&g_log[g_cur], "this");
    log_flush_ring();
  } else if (!busy) {
    g_stuck_told = 0;
  }
  if (swap && now > swap + STUCK_NS && !g_swap_told) {
    g_swap_told = 1;
    debugPrintf("[gltrace] the swap has waited %llu ms for the GPU (frame %u); what it was given:\n",
                (unsigned long long)((now - swap) / 1000000), (unsigned)g_log[g_cur].frame);
    dump_frame(&g_log[g_cur ^ 1], "previous");
    dump_frame(&g_log[g_cur], "this");
    FrameLog *l = &g_log[g_cur];
    for (uint32_t i = 0; i < l->n; i++)
      dump_prog(l->ops[i].prog);
    log_flush_ring();
  }
}
