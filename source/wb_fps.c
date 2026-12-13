/* wb_fps.c -- [perf]: low frame rate and CPU reports in debug.log.
 * (The on-screen FPS counter is gone: Status Monitor's, through SaltyNX,
 * wb_saltynx.c, does that job.) MIT. */
#include <stdint.h>
#include <stdio.h>
#include <switch.h>

#include "wb.h"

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
