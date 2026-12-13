/* wb_video.c -- the intro video (MBVideoActivity on Android: res/raw/
 * mf_tegra.mp4, the NVIDIA Tegra logo film), played in the game's window.
 *
 * The game asks for it once, from android_main, through
 * MBNativeActivity.play_intro_video and goes on loading; on a phone the
 * activity covered the screen meanwhile. Here the GL context belongs to the
 * game's GL thread (directx_thread), so the request is only noted
 * (wb_video_request) and the GL thread plays the video at its next swap
 * (wb_video_at_swap, from port_gl_before_swap), presenting its own pictures,
 * then hands the frame back. Loading goes on meanwhile as far as it can
 * without the GL thread.
 *
 * Setup: the film is unpacked from the APK to <game folder>/videos/ once
 * (wb_setup_video). Decoding: a small FFmpeg (tools/build_ffmpeg.sh: the MP4
 * demuxer, H.264, MPEG-4 and AAC), single-threaded, behind wb_video_ff.h.
 * Picture: the decoder's YUV 4:2:0 planes as three luminance textures, drawn
 * letterboxed by a BT.601 shader; the game's GL state is saved before and
 * put back after. Sound: the AAC frames, resampled to the device's rate,
 * through a ring to a thread of their own that writes them to audout while
 * the game's OpenSL player is paused. + / A / B skip. Pacing: the clock
 * starts at the first picture; each picture waits for its time.
 *
 * [display] intro_video = false skips it. Without FFmpeg (WB_VIDEO unset)
 * the game goes on as if it had played. MIT. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "dcr_setup.h"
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

static volatile int g_requested;

void wb_video_request(void) {
  if (!g_wb_cfg.intro_video) {
    debugPrintf("[video] intro video: off (config.ini)\n");
    return;
  }
  g_requested = 1;
}

#if !WB_VIDEO

void wb_video_at_swap(void) {
  if (g_requested) {
    g_requested = 0;
    debugPrintf("[video] intro video: skipped (built without FFmpeg: tools/setup_deps.sh)\n");
  }
}

#else /* WB_VIDEO */

#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <stdlib.h>

#include "rt_applet.h"
#include "rt_audout.h"
#include "rt_window.h"
#include "wb_video_ff.h"

/* opensles.c */
void dcr_audio_pause(int paused);
int dcr_audio_out_open(void);
unsigned dcr_audio_out_rate(void);
void dcr_audio_out_submit(const int16_t *frames);

/* ---------------------------------------------------------------- GL */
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

static GLuint g_prog, g_tex[3];
static GLint g_a_pos, g_a_uv;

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

static int gl_setup(void) {
  if (g_prog)
    return 0;
  GLuint vs = compile(GL_VERTEX_SHADER, k_vs), fs = compile(GL_FRAGMENT_SHADER, k_fs);
  g_prog = glCreateProgram();
  glAttachShader(g_prog, vs);
  glAttachShader(g_prog, fs);
  glLinkProgram(g_prog);
  glDeleteShader(vs);
  glDeleteShader(fs);
  GLint ok = 0;
  glGetProgramiv(g_prog, GL_LINK_STATUS, &ok);
  if (!ok) {
    debugPrintf("[video] program does not link\n");
    glDeleteProgram(g_prog);
    g_prog = 0;
    return -1;
  }
  g_a_pos = glGetAttribLocation(g_prog, "a_pos");
  g_a_uv = glGetAttribLocation(g_prog, "a_uv");
  glGenTextures(3, g_tex);
  for (int i = 0; i < 3; i++) {
    glBindTexture(GL_TEXTURE_2D, g_tex[i]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  }
  return 0;
}

static void gl_release(void) {
  if (!g_prog)
    return;
  glDeleteTextures(3, g_tex);
  glDeleteProgram(g_prog);
  g_prog = 0;
}

/* What the engine may have cached and the player changes. */
typedef struct {
  GLint prog, active_tex, tex[3], array_buf, elem_buf, fbo, viewport[4], unpack;
  GLboolean blend, depth, cull, scissor, stencil;
  GLint attr_on[2];
  GLfloat clear[4];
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
  glGetVertexAttribiv((GLuint)g_a_pos, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &s->attr_on[0]);
  glGetVertexAttribiv((GLuint)g_a_uv, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &s->attr_on[1]);
}

static void set_cap(GLenum cap, GLboolean on) {
  if (on)
    glEnable(cap);
  else
    glDisable(cap);
}

static void gl_restore(const GlState *s) {
  for (int i = 0; i < 3; i++) {
    glActiveTexture(GL_TEXTURE0 + i);
    glBindTexture(GL_TEXTURE_2D, (GLuint)s->tex[i]);
  }
  glActiveTexture((GLenum)s->active_tex);
  glUseProgram(s->prog && glIsProgram((GLuint)s->prog) ? (GLuint)s->prog : 0);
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
  if (s->attr_on[0])
    glEnableVertexAttribArray((GLuint)g_a_pos);
  else
    glDisableVertexAttribArray((GLuint)g_a_pos);
  if (s->attr_on[1])
    glEnableVertexAttribArray((GLuint)g_a_uv);
  else
    glDisableVertexAttribArray((GLuint)g_a_uv);
}

/* One plane: rows copied tight when the decoder pads them (GLES 2 has no
 * GL_UNPACK_ROW_LENGTH). */
static uint8_t *g_tight;
static size_t g_tight_cap;

static void upload(int i, const uint8_t *data, int linesize, int w, int h, int realloc_tex) {
  const uint8_t *src = data;
  if (linesize != w) {
    size_t need = (size_t)w * (size_t)h;
    if (need > g_tight_cap) {
      free(g_tight);
      g_tight = malloc(need);
      g_tight_cap = g_tight ? need : 0;
      if (!g_tight)
        return;
    }
    for (int y = 0; y < h; y++)
      memcpy(g_tight + (size_t)y * w, data + (size_t)y * linesize, (size_t)w);
    src = g_tight;
  }
  glActiveTexture(GL_TEXTURE0 + i);
  glBindTexture(GL_TEXTURE_2D, g_tex[i]);
  if (realloc_tex)
    glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, w, h, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, src);
  else
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_LUMINANCE, GL_UNSIGNED_BYTE, src);
}

static void draw(const WbVidPic *f, int realloc_tex) {
  int ww = 1280, wh = 720;
  dcr_window_size(&ww, &wh);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  upload(0, f->plane[0], f->linesize[0], f->w, f->h, realloc_tex);
  upload(1, f->plane[1], f->linesize[1], (f->w + 1) / 2, (f->h + 1) / 2, realloc_tex);
  upload(2, f->plane[2], f->linesize[2], (f->w + 1) / 2, (f->h + 1) / 2, realloc_tex);

  double pic = (double)f->w * f->sar / (double)f->h, win = (double)ww / (double)wh;
  float sx = 1.0f, sy = 1.0f;
  if (pic > win)
    sy = (float)(win / pic);
  else
    sx = (float)(pic / win);
  const GLfloat quad[] = {-sx, -sy, 0, 1, sx, -sy, 1, 1, -sx, sy, 0, 0, sx, sy, 1, 0};

  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glViewport(0, 0, ww, wh);
  glDisable(GL_BLEND);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_CULL_FACE);
  glDisable(GL_SCISSOR_TEST);
  glDisable(GL_STENCIL_TEST);
  glClearColor(0, 0, 0, 1);
  glClear(GL_COLOR_BUFFER_BIT);
  glUseProgram(g_prog);
  glUniform1i(glGetUniformLocation(g_prog, "t_y"), 0);
  glUniform1i(glGetUniformLocation(g_prog, "t_u"), 1);
  glUniform1i(glGetUniformLocation(g_prog, "t_v"), 2);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
  glEnableVertexAttribArray((GLuint)g_a_pos);
  glEnableVertexAttribArray((GLuint)g_a_uv);
  glVertexAttribPointer((GLuint)g_a_pos, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), quad);
  glVertexAttribPointer((GLuint)g_a_uv, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), quad + 2);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  glDisableVertexAttribArray((GLuint)g_a_pos);
  glDisableVertexAttribArray((GLuint)g_a_uv);
}

/* ---------------------------------------------------------------- sound
 * MP4s interleave their sound in runs: written straight from the decode
 * loop, each blocking write would hold the pictures back. So the decoded
 * sound is resampled to the device's rate into a ring, and a thread of its
 * own writes it out a block at a time (the write blocks: the pacing). */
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

static int audio_start(void) {
  g_ring_r = g_ring_w = 0;
  g_rs_pos = 0;
  g_rs_prev[0] = g_rs_prev[1] = 0;
  g_audio_run = 1;
  g_audio_flush = 0;
  if (dcr_audio_out_open() != 0)
    return -1;
  if (R_FAILED(threadCreate(&g_audio_thread, audio_thread, NULL, NULL, 0x8000, 0x2A, -2)))
    return -1;
  if (R_FAILED(threadStart(&g_audio_thread))) {
    threadClose(&g_audio_thread);
    return -1;
  }
  return 0;
}

static void audio_stop(int flush) {
  if (flush)
    g_audio_flush = 1;
  else
    g_audio_run = 0;
  threadWaitForExit(&g_audio_thread);
  threadClose(&g_audio_thread);
  g_audio_run = 0;
}

static void ring_put(int16_t l, int16_t r) {
  while (g_ring_w - g_ring_r >= RING_FRAMES && g_audio_run)
    svcSleepThread(2000000LL);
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

/* ---------------------------------------------------------------- skip */
static PadState g_vpad;
static int g_vpad_ready;

static int skip_pressed(void) {
  if (!g_vpad_ready) {
    padInitializeDefault(&g_vpad);
    g_vpad_ready = 1;
  }
  padUpdate(&g_vpad);
  return (padGetButtonsDown(&g_vpad) & (HidNpadButton_Plus | HidNpadButton_A | HidNpadButton_B)) != 0;
}

/* ---------------------------------------------------------------- play */
static uint64_t now_us(void) { return armTicksToNs(armGetSystemTick()) / 1000; }

static void play(void) {
  char path[512], url[520], info[160];
  rt_root_path(path, sizeof path, VIDEO_FILE);
  snprintf(url, sizeof url, "file:%s", path); /* "sdmc:" alone FFmpeg takes for a protocol */
  WbVid *v = wbvid_open(url, info, sizeof info);
  if (!v || gl_setup() != 0) {
    debugPrintf("[video] %s: %s\n", VIDEO_FILE, v ? "no GL program" : info);
    wbvid_close(v);
    return;
  }
  debugPrintf("[video] %s: %s\n", VIDEO_FILE, info);
  EGLDisplay dpy = eglGetCurrentDisplay();
  EGLSurface surf = eglGetCurrentSurface(EGL_DRAW);

  int sound = wbvid_has_audio(v);
  if (sound) {
    dcr_audio_pause(1); /* the game's OpenSL player waits meanwhile */
    svcSleepThread(100000000LL); /* a buffer it was playing goes out first: one thread submits */
    if (audio_start() != 0) {
      debugPrintf("[video] no sound output: playing without sound\n");
      dcr_audio_pause(0);
      sound = 0;
    }
  }
  GlState saved;
  gl_save(&saved);

  WbVidPic pic;
  uint64_t t0 = 0;
  int tex_w = 0, tex_h = 0, shown = 0, late = 0, skipped = 0, ended = 0;
  while (!rt_exit_requested()) {
    if (skip_pressed()) {
      skipped = 1;
      break;
    }
    if (!rt_focused()) { /* HOME: wait, the clock stopped with us */
      svcSleepThread(50000000LL);
      t0 += 50000;
      continue;
    }
    int r = wbvid_next(v, &pic, sound ? queue_audio : NULL, NULL);
    if (r <= 0) {
      ended = 1;
      break;
    }
    if (!shown && !late)
      t0 = now_us();
    uint64_t due = t0 + (uint64_t)pic.pts_us, now = now_us();
    if (now + 1000 < due) {
      svcSleepThread((int64_t)(due - now) * 1000);
    } else if (now > due + 100000) { /* over 100 ms late: decoded, not drawn */
      late++;
      continue;
    }
    int realloc_tex = pic.w != tex_w || pic.h != tex_h;
    tex_w = pic.w;
    tex_h = pic.h;
    draw(&pic, realloc_tex);
    eglSwapBuffers(dpy, surf);
    shown++;
  }
  if (sound) {
    audio_stop(ended && !skipped);
    dcr_audio_pause(0);
  }
  gl_restore(&saved);
  gl_release();
  free(g_tight);
  g_tight = NULL;
  g_tight_cap = 0;
  wbvid_close(v);
  debugPrintf("[video] %d pictures shown, %d late%s\n", shown, late, skipped ? ", skipped" : "");
}

/* port_gl_before_swap, on the GL thread. */
void wb_video_at_swap(void) {
  if (!g_requested)
    return;
  g_requested = 0;
  play();
}

#endif /* WB_VIDEO */
