/* wb_fps.c -- [display] show_fps: frames per second in the top-left corner.
 *
 * Drawn just before each present with nothing but glScissor + glClear (no
 * shader, no buffer, no texture: the game's state is untouched but for the
 * few values saved and put back here), as a 3x5 pixel font scaled up.
 * Updated twice a second; the number is presented frames per second. MIT. */
#include <GLES2/gl2.h>
#include <stdint.h>
#include <stdio.h>
#include <switch.h>

#include "rt_window.h"
#include "wb.h"

#define SCALE 4 /* screen pixels per font pixel */
#define X0 12
#define Y0 12

/* 3x5 glyphs, a row a nibble (bit 2 left), top row first. */
static const uint8_t k_digits[10][5] = {
    {7, 5, 5, 5, 7}, {2, 6, 2, 2, 7}, {7, 1, 7, 4, 7}, {7, 1, 7, 1, 7}, {5, 5, 7, 1, 1},
    {7, 4, 7, 1, 7}, {7, 4, 7, 5, 7}, {7, 1, 1, 1, 1}, {7, 5, 7, 5, 7}, {7, 5, 7, 1, 7},
};
static const uint8_t k_F[5] = {7, 4, 6, 4, 4};
static const uint8_t k_P[5] = {7, 5, 7, 4, 4};
static const uint8_t k_S[5] = {7, 4, 7, 1, 7};

static unsigned g_fps;
static uint64_t g_t0;
static unsigned g_frames;

static void rect(int x, int y, int w, int h, int fb_h) {
  /* GL's origin is bottom-left; ours is top-left. */
  glScissor(x, fb_h - y - h, w, h);
  glClear(GL_COLOR_BUFFER_BIT);
}

static int glyph(const uint8_t g[5], int x, int y, int fb_h) {
  for (int r = 0; r < 5; r++)
    for (int c = 0; c < 3; c++)
      if (g[r] & (4 >> c))
        rect(x + c * SCALE, y + r * SCALE, SCALE, SCALE, fb_h);
  return x + 4 * SCALE;
}

void wb_fps_frame(void) {
  uint64_t now = armTicksToNs(armGetSystemTick());
  if (!g_t0)
    g_t0 = now;
  g_frames++;
  if (now - g_t0 >= 500000000ull) {
    g_fps = (unsigned)((g_frames * 1000000000ull + (now - g_t0) / 2) / (now - g_t0));
    g_frames = 0;
    g_t0 = now;
  }
}

void wb_fps_draw(void) {
  if (!g_wb_cfg.show_fps)
    return;
  GLint fb = 0, box[4], vp[4];
  GLfloat cc[4];
  GLboolean mask[4], scissor = glIsEnabled(GL_SCISSOR_TEST);
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fb);
  glGetIntegerv(GL_SCISSOR_BOX, box);
  glGetIntegerv(GL_VIEWPORT, vp);
  glGetFloatv(GL_COLOR_CLEAR_VALUE, cc);
  glGetBooleanv(GL_COLOR_WRITEMASK, mask);
  if (fb)
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glEnable(GL_SCISSOR_TEST);
  glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  int fb_w = 1280, fb_h = 720;
  dcr_window_size(&fb_w, &fb_h);

  char num[8];
  int n = snprintf(num, sizeof num, "%u", g_fps > 999 ? 999 : g_fps);
  int w = (4 + n) * 4 * SCALE + 2 * SCALE; /* "FPS " + digits */
  glClearColor(0.f, 0.f, 0.f, 0.6f);
  rect(X0 - SCALE, Y0 - SCALE, w, 7 * SCALE, fb_h);

  /* green at 50 and up, yellow from 25, red below */
  float r = g_fps >= 50 ? 0.3f : 1.f, g = g_fps >= 25 ? 1.f : 0.3f;
  glClearColor(r, g, 0.3f, 1.f);
  int x = X0;
  x = glyph(k_F, x, Y0, fb_h);
  x = glyph(k_P, x, Y0, fb_h);
  x = glyph(k_S, x, Y0, fb_h);
  x += 2 * SCALE;
  for (int i = 0; i < n; i++)
    x = glyph(k_digits[num[i] - '0'], x, Y0, fb_h);

  glClearColor(cc[0], cc[1], cc[2], cc[3]);
  glColorMask(mask[0], mask[1], mask[2], mask[3]);
  glScissor(box[0], box[1], box[2], box[3]);
  if (!scissor)
    glDisable(GL_SCISSOR_TEST);
  if (fb)
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)fb);
  (void)vp;
}

/* ------------------------------------------------------------ [perf]
 * The UI thread, every pass. Once a minute: where the CPU went (the
 * runtime's [cpu] line). A stretch of low frame rate (under 20 for 3 s,
 * hardware 2026-12-12: "the fps drops for a while, then recovers") gets its
 * own lines when it starts and ends: frame rate, the CPU per thread over it,
 * the SD reads over it, the heap -- what it was waiting on. */
#include "dcr_boost.h"
#include "gl_layer.h"
#include "util.h"

void dcr_io_read_stats(uint64_t *calls, uint64_t *bytes, uint64_t *ticks); /* bionic_io.h */

void wb_perf_poll(void) {
  static uint64_t t_sec, t_min, ep_t0;
  static uint32_t f_sec;
  static int low_s, ok_s, in_ep;
  static unsigned ep_min, ep_frames0;
  static uint64_t io0[3];
  uint64_t now = armTicksToNs(armGetSystemTick());
  uint32_t f = dcr_gl_frames();
  if (!t_sec) {
    t_sec = t_min = now;
    f_sec = f;
    dcr_boost_cpu_report(); /* the first snapshot */
    return;
  }
  if (now - t_sec < 1000000000ull)
    return;
  unsigned fps = (unsigned)((uint64_t)(f - f_sec) * 1000000000ull / (now - t_sec));
  t_sec = now;
  f_sec = f;
  if (!f)
    return;

  if (fps < 20) {
    low_s++, ok_s = 0;
  } else if (fps >= 25) {
    ok_s++, low_s = 0;
  }
  if (!in_ep && low_s >= 3) {
    in_ep = 1;
    ep_t0 = now;
    ep_min = fps;
    ep_frames0 = f;
    dcr_io_read_stats(&io0[0], &io0[1], &io0[2]);
    debugPrintf("[perf] the frame rate fell under 20 (now %u); before it:\n", fps);
    dcr_boost_cpu_report();
    wb_mem_report(1);
  } else if (in_ep) {
    if (fps < ep_min)
      ep_min = fps;
    if (ok_s >= 3) {
      in_ep = 0;
      uint64_t io[3];
      dcr_io_read_stats(&io[0], &io[1], &io[2]);
      uint64_t secs = (now - ep_t0) / 1000000000ull;
      debugPrintf("[perf] low frame rate for %llu s (%u fps on average, %u at worst); SD reads in it: %llu "
                  "(%llu KB, %llu ms); during it:\n",
                  (unsigned long long)secs, secs ? (unsigned)((f - ep_frames0) / secs) : 0, ep_min,
                  (unsigned long long)(io[0] - io0[0]), (unsigned long long)((io[1] - io0[1]) >> 10),
                  (unsigned long long)armTicksToNs(io[2] - io0[2]) / 1000000ull);
      dcr_boost_cpu_report();
      t_min = now;
    }
  }
  if (!in_ep && now - t_min >= 60000000000ull) {
    t_min = now;
    dcr_boost_cpu_report();
  }
}
