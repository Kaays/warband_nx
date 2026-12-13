/* wb_video.c -- the intro video (MBVideoActivity on Android: res/raw/
 * mf_tegra.mp4, the NVIDIA Tegra logo film, 6 s of 720p24 H.264 + AAC).
 *
 * The game asks for it once, from android_main, through
 * MBNativeActivity.play_intro_video, and goes on starting; on a phone the
 * activity covered the screen meanwhile. Here every GL call of the game is
 * made on one thread (its "directx thread", which owns the context), and
 * at that moment that thread is compiling the game's ~100 shader programs:
 * some 8 s with no frame (hardware 2026-12-13: black, then the video after
 * it, then the game). So the video plays along with that work instead:
 *
 *   - a decoding thread of its own (FFmpeg, behind wb_video_ff.h) fills a
 *     ring of pictures (YUV 4:2:0, copied tight) and the sound ring;
 *   - a sound thread writes the sound to audout, the game's OpenSL player
 *     paused meanwhile; it starts with the first picture shown;
 *   - the GL thread shows them: whenever it passes one of the game's GL
 *     calls the port wraps (shader compiling and linking, texture and
 *     buffer uploads: wb_video_poll) and a picture is due, that picture is
 *     drawn and presented between two of the game's calls (the game's GL
 *     state saved and put back around it); and at each of the game's own
 *     swaps (wb_video_at_swap) the current picture is drawn over the game's
 *     frame, so its loading screens wait until the film is over.
 * A picture whose time is past when a newer one is also due is dropped (the
 * GL thread stuck in one long call). + / A / B skip.
 *
 * Setup: the film is unpacked from the APK to <game folder>/videos/ once
 * (wb_setup_video). [display] intro_video = false skips it. Without FFmpeg
 * (WB_VIDEO unset) the game goes on as if it had played. MIT. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "dcr_setup.h"
#include "rt_window.h"
#include "util.h"
#include "wb.h"

#define VIDEO_ENTRY "res/raw/mf_tegra.mp4"
#define VIDEO_FILE "videos/mf_tegra.mp4"

/* ------------------------------------------------------------- setup */
void wb_setup_video(RtSetupCtx *ctx) {
  if (!ctx->apk)
    return;
  int idx = mz_zip_reader_locate_file(ctx->apk, VIDEO_ENTRY, NULL, 0);
  if (idx < 0) {
    debugPrintf("[video] the APK has no %s: no intro video\n", VIDEO_ENTRY);
    return;
  }
  mz_zip_archive_file_stat st;
  if (!mz_zip_reader_file_stat(ctx->apk, (mz_uint)idx, &st))
    return;
  char dst[512];
  rt_root_path(dst, sizeof dst, VIDEO_FILE);
  unsigned long crc = 0, size = 0;
  if (rt_setup_stamp_get("video", &crc, &size) && crc == st.m_crc32 && size == st.m_uncomp_size &&
      rt_file_size(dst) == (long)st.m_uncomp_size)
    return;
  if (rt_setup_extract_entry(ctx->apk, idx, dst, "Unpacking the intro video", ctx->p0, ctx->p1) == 0)
    rt_setup_stamp_set("video", st.m_crc32, (unsigned long)st.m_uncomp_size);
}

/* V_SPIN: the film is over (or there is none) and the game has not shown
 * its first frame yet: a small spinner until it does. */
enum { V_IDLE, V_REQUESTED, V_PLAYING, V_SPIN, V_DONE };
static volatile int g_state = V_IDLE;
static int g_game_swapped; /* the game has presented a frame of its own */

void wb_video_request(void) {
  if (!g_wb_cfg.intro_video) {
    debugPrintf("[video] intro video: off (config.ini)\n");
    return;
  }
  if (g_state == V_IDLE)
    g_state = V_REQUESTED;
}

#if !WB_VIDEO

static void service(int at_swap) {
  (void)at_swap;
  if (g_state == V_REQUESTED) {
    g_state = g_game_swapped ? V_DONE : V_SPIN;
    debugPrintf("[video] intro video: skipped (built without FFmpeg: tools/setup_deps.sh)\n");
  }
}

#else /* WB_VIDEO */

#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <stdlib.h>

#include "rt_applet.h"
#include "rt_audout.h"
#include "wb_video_ff.h"

/* opensles.c */
void dcr_audio_pause(int paused);
int dcr_audio_out_open(void);
unsigned dcr_audio_out_rate(void);
void dcr_audio_out_submit(const int16_t *frames);

static uint64_t now_us(void) { return armTicksToNs(armGetSystemTick()) / 1000; }

/* ======================================================= the decoding side */
#define NSLOT 12 /* half a second of pictures (1.4 MB each) */
typedef struct {
  uint8_t *buf; /* Y, then U, then V, each tight */
  size_t cap;
  int w, h;
  double sar;
  int64_t pts_us;
} Slot;
static Slot g_slot[NSLOT];
static volatile unsigned g_rd, g_wr; /* pictures taken / put; wr - rd queued */
static volatile int g_dec_eof, g_dec_stop;
static WbVid *g_vid;
static Thread g_dec_thread;
static int g_sound;
static volatile uint64_t g_t0; /* the clock: 0 until the first picture is shown */

/* Sound: resampled to the device's rate into a ring, written out a block at
 * a time by a thread of its own (the write blocks: the pacing). */
#define RING_FRAMES (48000 * 2) /* two seconds */
static int16_t g_ring[RING_FRAMES * 2];
static volatile unsigned g_ring_r, g_ring_w; /* frame counts; w - r = queued */
static volatile int g_audio_run, g_audio_flush;
static Thread g_audio_thread;
static uint32_t g_rs_pos; /* 16.16, in source frames; frame -1 is g_rs_prev */
static int16_t g_rs_prev[2];

static void audio_thread(void *arg) {
  (void)arg;
  static int16_t block[RT_AUDOUT_FRAMES * 2];
  while (g_audio_run && !g_t0) /* in step with the pictures */
    svcSleepThread(2000000LL);
  while (g_audio_run) {
    unsigned q = g_ring_w - g_ring_r;
    if (q < RT_AUDOUT_FRAMES && !(g_audio_flush && q)) {
      if (g_audio_flush && !q)
        break;
      svcSleepThread(5000000LL);
      continue;
    }
    unsigned n = q > RT_AUDOUT_FRAMES ? RT_AUDOUT_FRAMES : q;
    for (unsigned i = 0; i < RT_AUDOUT_FRAMES; i++) {
      unsigned k = (g_ring_r + i) % RING_FRAMES;
      block[i * 2] = i < n ? g_ring[k * 2] : 0;
      block[i * 2 + 1] = i < n ? g_ring[k * 2 + 1] : 0;
    }
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    g_ring_r += n;
    dcr_audio_out_submit(block);
  }
}

static void ring_put(int16_t l, int16_t r) {
  while (g_ring_w - g_ring_r >= RING_FRAMES && g_audio_run)
    svcSleepThread(2000000LL);
  if (!g_audio_run)
    return;
  unsigned k = g_ring_w % RING_FRAMES;
  g_ring[k * 2] = l;
  g_ring[k * 2 + 1] = r;
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  g_ring_w++;
}

/* The decoder's stereo s16 at `rate`, linearly resampled into the ring. */
static void queue_audio(const int16_t *pcm, int frames, int rate, void *ud) {
  (void)ud;
  if (frames <= 0)
    return;
  unsigned out = dcr_audio_out_rate();
  uint32_t step = (uint32_t)(((uint64_t)(rate > 0 ? rate : 44100) << 16) / (out ? out : 48000));
  for (;;) {
    uint32_t i = g_rs_pos >> 16, t = g_rs_pos & 0xffff;
    if (i >= (uint32_t)frames)
      break;
    const int16_t *a = i ? pcm + (i - 1) * 2 : g_rs_prev, *b = pcm + i * 2;
    ring_put((int16_t)(a[0] + (int32_t)(((int64_t)(b[0] - a[0]) * t) >> 16)),
             (int16_t)(a[1] + (int32_t)(((int64_t)(b[1] - a[1]) * t) >> 16)));
    g_rs_pos += step;
  }
  g_rs_pos -= (uint32_t)frames << 16;
  g_rs_prev[0] = pcm[(frames - 1) * 2];
  g_rs_prev[1] = pcm[(frames - 1) * 2 + 1];
}

static void copy_plane(uint8_t *dst, const uint8_t *src, int linesize, int w, int h) {
  if (linesize == w) {
    memcpy(dst, src, (size_t)w * (size_t)h);
    return;
  }
  for (int y = 0; y < h; y++)
    memcpy(dst + (size_t)y * w, src + (size_t)y * linesize, (size_t)w);
}

static void dec_thread(void *arg) {
  (void)arg;
  WbVidPic pic;
  uint64_t busy = 0;
  int n = 0;
  while (!g_dec_stop) {
    while (g_wr - g_rd >= NSLOT && !g_dec_stop)
      svcSleepThread(2000000LL);
    if (g_dec_stop)
      break;
    uint64_t t = now_us();
    int r = wbvid_next(g_vid, &pic, g_sound ? queue_audio : NULL, NULL);
    if (r <= 0)
      break;
    Slot *s = &g_slot[g_wr % NSLOT];
    int cw = (pic.w + 1) / 2, ch = (pic.h + 1) / 2;
    size_t ysz = (size_t)pic.w * (size_t)pic.h, csz = (size_t)cw * (size_t)ch;
    if (s->cap < ysz + 2 * csz) {
      free(s->buf);
      s->buf = malloc(ysz + 2 * csz);
      s->cap = s->buf ? ysz + 2 * csz : 0;
      if (!s->buf)
        break;
    }
    copy_plane(s->buf, pic.plane[0], pic.linesize[0], pic.w, pic.h);
    copy_plane(s->buf + ysz, pic.plane[1], pic.linesize[1], cw, ch);
    copy_plane(s->buf + ysz + csz, pic.plane[2], pic.linesize[2], cw, ch);
    s->w = pic.w;
    s->h = pic.h;
    s->sar = pic.sar;
    s->pts_us = pic.pts_us;
    busy += now_us() - t;
    n++;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    g_wr++;
  }
  if (n)
    debugPrintf("[video] decoded %d pictures, %.1f ms each on average\n", n, (double)busy / n / 1000.0);
  g_dec_eof = 1;
}

/* ============================================================ the GL side */
static const char *k_vs =
    "attribute vec2 a_pos;\n"
    "attribute vec2 a_uv;\n"
    "varying vec2 v_uv;\n"
    "void main() { v_uv = a_uv; gl_Position = vec4(a_pos, 0.0, 1.0); }\n";

/* BT.601, limited range (what H.264 encoders of the time wrote). */
static const char *k_fs =
    "precision mediump float;\n"
    "varying vec2 v_uv;\n"
    "uniform sampler2D t_y, t_u, t_v;\n"
    "void main() {\n"
    "  float y = 1.1643 * (texture2D(t_y, v_uv).r - 0.0625);\n"
    "  float u = texture2D(t_u, v_uv).r - 0.5;\n"
    "  float v = texture2D(t_v, v_uv).r - 0.5;\n"
    "  gl_FragColor = vec4(y + 1.5958 * v, y - 0.39173 * u - 0.81290 * v, y + 2.017 * u, 1.0);\n"
    "}\n";

/* Our two attributes, bound to these locations before the link. */
enum { A_POS = 0, A_UV = 1 };
static GLuint g_prog, g_tex[3];
static GLint g_u_tex[3];
static int g_tex_w, g_tex_h, g_have_pic;
static double g_pic_sar = 1.0;

static GLuint compile(GLenum type, const char *src) {
  GLuint s = glCreateShader(type);
  glShaderSource(s, 1, &src, NULL);
  glCompileShader(s);
  GLint ok = 0;
  glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    char log[256];
    glGetShaderInfoLog(s, sizeof log, NULL, log);
    debugPrintf("[video] shader: %s\n", log);
  }
  return s;
}

/* What the engine has set and the player changes. Saved before and put back
 * after each picture: the player runs between two of the game's calls,
 * possibly in the middle of one of its frames. The game never disables an
 * attribute array nor changes the colour mask (its GL imports). */
typedef struct {
  GLint prog, active_tex, tex[3], array_buf, elem_buf, fbo, viewport[4], unpack;
  GLboolean blend, depth, cull, scissor, stencil;
  GLfloat clear[4];
  struct {
    GLint on, size, type, norm, stride, buf;
    void *ptr;
  } attr[2];
} GlState;

static void gl_save(GlState *s) {
  glGetIntegerv(GL_CURRENT_PROGRAM, &s->prog);
  glGetIntegerv(GL_ACTIVE_TEXTURE, &s->active_tex);
  for (int i = 0; i < 3; i++) {
    glActiveTexture(GL_TEXTURE0 + i);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &s->tex[i]);
  }
  glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &s->array_buf);
  glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING, &s->elem_buf);
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &s->fbo);
  glGetIntegerv(GL_VIEWPORT, s->viewport);
  glGetIntegerv(GL_UNPACK_ALIGNMENT, &s->unpack);
  glGetFloatv(GL_COLOR_CLEAR_VALUE, s->clear);
  s->blend = glIsEnabled(GL_BLEND);
  s->depth = glIsEnabled(GL_DEPTH_TEST);
  s->cull = glIsEnabled(GL_CULL_FACE);
  s->scissor = glIsEnabled(GL_SCISSOR_TEST);
  s->stencil = glIsEnabled(GL_STENCIL_TEST);
  for (GLuint i = 0; i < 2; i++) {
    glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &s->attr[i].on);
    glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_SIZE, &s->attr[i].size);
    glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_TYPE, &s->attr[i].type);
    glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_NORMALIZED, &s->attr[i].norm);
    glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_STRIDE, &s->attr[i].stride);
    glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING, &s->attr[i].buf);
    glGetVertexAttribPointerv(i, GL_VERTEX_ATTRIB_ARRAY_POINTER, &s->attr[i].ptr);
  }
}

static void set_cap(GLenum cap, GLboolean on) {
  if (on)
    glEnable(cap);
  else
    glDisable(cap);
}

static void gl_restore(const GlState *s) {
  for (GLuint i = 0; i < 2; i++) {
    glBindBuffer(GL_ARRAY_BUFFER, (GLuint)s->attr[i].buf);
    glVertexAttribPointer(i, s->attr[i].size, (GLenum)s->attr[i].type, (GLboolean)s->attr[i].norm,
                          s->attr[i].stride, s->attr[i].ptr);
    if (s->attr[i].on)
      glEnableVertexAttribArray(i);
    else
      glDisableVertexAttribArray(i);
  }
  for (int i = 0; i < 3; i++) {
    glActiveTexture(GL_TEXTURE0 + i);
    glBindTexture(GL_TEXTURE_2D, (GLuint)s->tex[i]);
  }
  glActiveTexture((GLenum)s->active_tex);
  glUseProgram((GLuint)s->prog);
  glBindBuffer(GL_ARRAY_BUFFER, (GLuint)s->array_buf);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, (GLuint)s->elem_buf);
  glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)s->fbo);
  glViewport(s->viewport[0], s->viewport[1], s->viewport[2], s->viewport[3]);
  glPixelStorei(GL_UNPACK_ALIGNMENT, s->unpack);
  glClearColor(s->clear[0], s->clear[1], s->clear[2], s->clear[3]);
  set_cap(GL_BLEND, s->blend);
  set_cap(GL_DEPTH_TEST, s->depth);
  set_cap(GL_CULL_FACE, s->cull);
  set_cap(GL_SCISSOR_TEST, s->scissor);
  set_cap(GL_STENCIL_TEST, s->stencil);
}

static int gl_setup(void) {
  GlState saved;
  gl_save(&saved);
  GLuint vs = compile(GL_VERTEX_SHADER, k_vs), fs = compile(GL_FRAGMENT_SHADER, k_fs);
  g_prog = glCreateProgram();
  glAttachShader(g_prog, vs);
  glAttachShader(g_prog, fs);
  glBindAttribLocation(g_prog, A_POS, "a_pos");
  glBindAttribLocation(g_prog, A_UV, "a_uv");
  glLinkProgram(g_prog);
  glDeleteShader(vs);
  glDeleteShader(fs);
  GLint ok = 0;
  glGetProgramiv(g_prog, GL_LINK_STATUS, &ok);
  if (!ok) {
    debugPrintf("[video] program does not link\n");
    glDeleteProgram(g_prog);
    g_prog = 0;
    gl_restore(&saved);
    return -1;
  }
  g_u_tex[0] = glGetUniformLocation(g_prog, "t_y");
  g_u_tex[1] = glGetUniformLocation(g_prog, "t_u");
  g_u_tex[2] = glGetUniformLocation(g_prog, "t_v");
  glGenTextures(3, g_tex);
  for (int i = 0; i < 3; i++) {
    glActiveTexture(GL_TEXTURE0 + i);
    glBindTexture(GL_TEXTURE_2D, g_tex[i]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  }
  g_tex_w = g_tex_h = g_have_pic = 0;
  gl_restore(&saved);
  return 0;
}

static void gl_release(void) {
  if (!g_prog)
    return;
  glDeleteTextures(3, g_tex);
  glDeleteProgram(g_prog);
  g_prog = 0;
}

/* The picture into the three textures (state: the caller saved it). */
static void upload(const Slot *s) {
  int cw = (s->w + 1) / 2, ch = (s->h + 1) / 2;
  const uint8_t *p[3] = {s->buf, s->buf + (size_t)s->w * s->h, s->buf + (size_t)s->w * s->h + (size_t)cw * ch};
  int realloc_tex = s->w != g_tex_w || s->h != g_tex_h;
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  for (int i = 0; i < 3; i++) {
    int w = i ? cw : s->w, h = i ? ch : s->h;
    glActiveTexture(GL_TEXTURE0 + i);
    glBindTexture(GL_TEXTURE_2D, g_tex[i]);
    if (realloc_tex)
      glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, w, h, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, p[i]);
    else
      glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_LUMINANCE, GL_UNSIGNED_BYTE, p[i]);
  }
  g_tex_w = s->w;
  g_tex_h = s->h;
  g_pic_sar = s->sar;
  g_have_pic = 1;
}

/* The current picture (black before the first) over the whole window. */
static void draw(void) {
  int ww = 1280, wh = 720;
  dcr_window_size(&ww, &wh);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glViewport(0, 0, ww, wh);
  glDisable(GL_BLEND);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_CULL_FACE);
  glDisable(GL_SCISSOR_TEST);
  glDisable(GL_STENCIL_TEST);
  glClearColor(0, 0, 0, 1);
  glClear(GL_COLOR_BUFFER_BIT);
  if (!g_have_pic)
    return;
  double pic = (double)g_tex_w * g_pic_sar / (double)g_tex_h, win = (double)ww / (double)wh;
  float sx = 1.0f, sy = 1.0f;
  if (pic > win)
    sy = (float)(win / pic);
  else
    sx = (float)(pic / win);
  const GLfloat quad[] = {-sx, -sy, 0, 1, sx, -sy, 1, 1, -sx, sy, 0, 0, sx, sy, 1, 0};
  glUseProgram(g_prog);
  for (int i = 0; i < 3; i++) {
    glActiveTexture(GL_TEXTURE0 + i);
    glBindTexture(GL_TEXTURE_2D, g_tex[i]);
    glUniform1i(g_u_tex[i], i);
  }
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  glEnableVertexAttribArray(A_POS);
  glEnableVertexAttribArray(A_UV);
  glVertexAttribPointer(A_POS, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), quad);
  glVertexAttribPointer(A_UV, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), quad + 2);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

/* ================================================================ control */
static PadState g_vpad;
static int g_vpad_ready;

static int skip_pressed(void) {
  static uint64_t last;
  uint64_t now = now_us();
  if (now < last + 10000) /* the GL calls come by the thousand while loading */
    return 0;
  last = now;
  if (!g_vpad_ready) {
    padInitializeDefault(&g_vpad);
    g_vpad_ready = 1;
  }
  padUpdate(&g_vpad);
  return (padGetButtonsDown(&g_vpad) & (HidNpadButton_Plus | HidNpadButton_A | HidNpadButton_B)) != 0;
}

static EGLContext g_ctx; /* the game's: the player runs only where it is current */
static int g_shown, g_late, g_mid, g_skipped;
static uint64_t g_unfocused_at, g_started_at;

static int start(void) {
  char path[512], url[520], info[160];
  rt_root_path(path, sizeof path, VIDEO_FILE);
  snprintf(url, sizeof url, "file:%s", path); /* "sdmc:" alone FFmpeg takes for a protocol */
  g_vid = wbvid_open(url, info, sizeof info);
  if (!g_vid) {
    debugPrintf("[video] %s: %s\n", VIDEO_FILE, info);
    return -1;
  }
  if (gl_setup() != 0) {
    wbvid_close(g_vid);
    g_vid = NULL;
    return -1;
  }
  debugPrintf("[video] %s: %s; plays while the game starts\n", VIDEO_FILE, info);
  g_ctx = eglGetCurrentContext();
  g_rd = g_wr = 0;
  g_dec_eof = g_dec_stop = 0;
  g_t0 = 0;
  g_shown = g_late = g_mid = g_skipped = 0;
  g_started_at = now_us();

  g_sound = wbvid_has_audio(g_vid);
  g_ring_r = g_ring_w = 0;
  g_rs_pos = 0;
  g_rs_prev[0] = g_rs_prev[1] = 0;
  g_audio_flush = 0;
  if (g_sound) {
    dcr_audio_pause(1);          /* the game's OpenSL player waits meanwhile */
    svcSleepThread(50000000LL);  /* a block it was writing goes out first: one thread submits */
    g_audio_run = 1;
    if (dcr_audio_out_open() != 0 ||
        R_FAILED(threadCreate(&g_audio_thread, audio_thread, NULL, NULL, 0x8000, 0x2A, -2)) ||
        R_FAILED(threadStart(&g_audio_thread))) {
      debugPrintf("[video] no sound output: playing without sound\n");
      g_audio_run = 0;
      g_sound = 0;
      dcr_audio_pause(0);
    }
  }
  /* Above the game's threads (59): the decoder must keep ahead of the
   * clock while the game compiles and loads on the other cores. */
  if (R_FAILED(threadCreate(&g_dec_thread, dec_thread, NULL, NULL, 0x10000, 0x2C, -2)) ||
      R_FAILED(threadStart(&g_dec_thread))) {
    debugPrintf("[video] no decoding thread\n");
    g_dec_eof = 1;
    return 0; /* finishes at once */
  }
  svcSetThreadCoreMask(g_dec_thread.handle, -1, 0x7);
  return 0;
}

static void finish(void) {
  int natural = g_dec_eof && !g_skipped;
  g_dec_stop = 1;
  if (g_sound && !natural)
    g_audio_run = 0; /* a decoder waiting for room in the sound ring returns */
  threadWaitForExit(&g_dec_thread);
  threadClose(&g_dec_thread);
  if (g_sound) {
    g_audio_flush = 1; /* played out: the last ~50 ms of sound go out */
    threadWaitForExit(&g_audio_thread);
    threadClose(&g_audio_thread);
    g_audio_run = 0;
    dcr_audio_pause(0);
  }
  wbvid_close(g_vid);
  g_vid = NULL;
  for (int i = 0; i < NSLOT; i++) {
    free(g_slot[i].buf);
    g_slot[i].buf = NULL;
    g_slot[i].cap = 0;
  }
  gl_release();
  g_state = g_game_swapped ? V_DONE : V_SPIN; /* until the game's first frame */
  debugPrintf("[video] %d pictures shown (%d between the game's calls), %d dropped%s; %.1f s\n", g_shown, g_mid,
              g_late, g_skipped ? ", skipped" : "", (double)(now_us() - g_started_at) / 1e6);
}

/* On the GL thread: at_swap = 1 from the game's eglSwapBuffers, 0 from one
 * of its other GL calls. */
static void service(int at_swap) {
  if (g_state == V_REQUESTED) {
    if (eglGetCurrentContext() == EGL_NO_CONTEXT)
      return; /* not the GL thread */
    if (start() != 0) {
      g_state = g_game_swapped ? V_DONE : V_SPIN;
      return;
    }
    g_state = V_PLAYING;
  }
  if (g_state != V_PLAYING || eglGetCurrentContext() != g_ctx)
    return;
  uint64_t now = now_us();
  if (!rt_focused()) { /* HOME: the clock waits */
    if (!g_unfocused_at)
      g_unfocused_at = now;
    return;
  }
  if (g_unfocused_at) {
    if (g_t0)
      g_t0 += now - g_unfocused_at;
    g_unfocused_at = 0;
  }
  if (skip_pressed()) {
    g_skipped = 1;
    finish();
    return;
  }

  /* The newest picture that is due; older due ones are dropped. */
  int newpic = 0, saved_ok = 0;
  GlState saved;
  while (g_rd != g_wr) {
    const Slot *s = &g_slot[g_rd % NSLOT];
    if (!g_t0)
      g_t0 = now - (uint64_t)s->pts_us; /* the clock starts at the first picture */
    if (g_t0 + (uint64_t)s->pts_us > now)
      break;
    if (g_wr - g_rd >= 2 && g_t0 + (uint64_t)g_slot[(g_rd + 1) % NSLOT].pts_us <= now) {
      g_rd++;
      g_late++;
      continue;
    }
    gl_save(&saved);
    saved_ok = 1;
    upload(s);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    g_rd++; /* the slot is free for the decoder again */
    newpic = 1;
    g_shown++;
    break;
  }

  if (at_swap) {
    /* The game's swap shows the film, not its frame. */
    if (!saved_ok)
      gl_save(&saved);
    draw();
    gl_restore(&saved);
  } else if (newpic) {
    EGLDisplay dpy = eglGetCurrentDisplay();
    EGLSurface surf = eglGetCurrentSurface(EGL_DRAW);
    if (surf != EGL_NO_SURFACE) {
      draw();
      eglSwapBuffers(dpy, surf); /* Mesa's own: not the game's swap */
      g_mid++;
    }
    gl_restore(&saved);
  } else if (saved_ok) {
    gl_restore(&saved);
  }

  if (g_dec_eof && g_rd == g_wr)
    finish(); /* the last picture stays up until the game's first frame */
}

#endif /* WB_VIDEO */

/* ================================================================ spinner
 * Eight squares in a ring, bottom right, one bright and turning ten times
 * a second, drawn with scissored clears (no shader, nothing to set up) and
 * presented between the game's GL calls like the film's pictures. The game
 * compiles its shaders for some seconds more after the film (hardware
 * 2026-12-13: black until its loading screen). */
#include <EGL/egl.h>
#include <GLES2/gl2.h>

static void spin_poll(void) {
  static uint64_t last_phase = ~0ull;
  if (eglGetCurrentContext() == EGL_NO_CONTEXT)
    return;
  EGLSurface surf = eglGetCurrentSurface(EGL_DRAW);
  if (surf == EGL_NO_SURFACE)
    return;
  uint64_t phase = armTicksToNs(armGetSystemTick()) / 100000000ull;
  if (phase == last_phase)
    return;
  last_phase = phase;
  GLint fbo, box[4];
  GLfloat clear[4];
  GLboolean sc = glIsEnabled(GL_SCISSOR_TEST);
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fbo);
  glGetIntegerv(GL_SCISSOR_BOX, box);
  glGetFloatv(GL_COLOR_CLEAR_VALUE, clear);

  int ww = 1280, wh = 720;
  dcr_window_size(&ww, &wh);
  int k = wh / 120; /* 6 px at 720p */
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glDisable(GL_SCISSOR_TEST);
  glClearColor(0, 0, 0, 1);
  glClear(GL_COLOR_BUFFER_BIT);
  glEnable(GL_SCISSOR_TEST);
  static const int off[8][2] = {{0, 10}, {7, 7}, {10, 0}, {7, -7}, {0, -10}, {-7, -7}, {-10, 0}, {-7, 7}};
  int cx = ww - 8 * k, cy = 8 * k, head = (int)(phase % 8);
  for (int i = 0; i < 8; i++) {
    int age = (head - i + 8) % 8; /* 0: the bright one, then fading behind it */
    float v = age == 0 ? 0.9f : age == 1 ? 0.55f : age == 2 ? 0.35f : 0.18f;
    /* a ring of radius 3k, squares of k */
    glScissor(cx + off[i][0] * 3 * k / 10 - k / 2, cy + off[i][1] * 3 * k / 10 - k / 2, k, k);
    glClearColor(v, v, v, 1);
    glClear(GL_COLOR_BUFFER_BIT);
  }
  eglSwapBuffers(eglGetCurrentDisplay(), surf); /* Mesa's own: not the game's swap */

  glScissor(box[0], box[1], box[2], box[3]);
  if (!sc)
    glDisable(GL_SCISSOR_TEST);
  glClearColor(clear[0], clear[1], clear[2], clear[3]);
  glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)fbo);
}

/* The film or the spinner owns the screen's swaps for now. */
int wb_video_busy(void) { return g_state == V_REQUESTED || g_state == V_PLAYING || g_state == V_SPIN; }

void wb_video_poll(void) {
  if (g_state == V_REQUESTED || g_state == V_PLAYING)
    service(0);
  else if (g_state == V_SPIN)
    spin_poll();
}

void wb_video_at_swap(void) {
  g_game_swapped = 1;
  if (g_state == V_REQUESTED || g_state == V_PLAYING)
    service(1);
  else if (g_state == V_SPIN)
    g_state = V_DONE; /* the game's own frames from here on */
}
