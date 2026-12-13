/* wb_clock.c -- [performance] cpu_mhz / gpu_mhz / ram_mhz: the clocks, set
 * through clkrst (system 8.0.0 and later). RAM: the console's own steps only
 * (1331 MHz in handheld, 1600 MHz docked); 1600 in handheld too, for whoever
 * wants it.
 *
 * Warband is bound by one thread: hardware 2026-12-12, [cpu] lines of a
 * whole session show one thread at 95-98% of a core, the frame rate falling
 * whenever the game has more to do (time passing quickly in a town, a
 * battle). The port aims at the stock clocks (default); cpu_mhz / gpu_mhz
 * are there for whoever wants more.
 *
 * The runtime's boost (start-up, a savegame being written, long frames)
 * otherwise uses the system's loading mode, which drops the GPU to its
 * 76.8 MHz minimum; with clkrst it is the CPU clock alone
 * (port_cpu_boost_set), the GPU left where it is.
 *
 * The clocks are set again when the game comes back from the HOME menu (the
 * system may have changed them) and the console's own back on exit. MIT. */
#include <stdint.h>
#include <switch.h>

#include "util.h"
#include "wb.h"

static const uint32_t k_cpu_mhz[] = {0, 1224, 1428, 1581, 1785};
static const uint32_t k_gpu_mhz[] = {0, 384, 460}; /* 384.0, 460.8 */
static const uint32_t k_ram_mhz[] = {0, 1600};

static ClkrstSession g_cpu, g_gpu, g_ram;
static int g_have_cpu, g_have_gpu, g_have_ram;
static uint32_t g_cpu_stock, g_gpu_stock, g_ram_stock; /* Hz, as found */
static uint32_t g_cpu_want, g_gpu_want, g_ram_want;    /* Hz; 0 = leave it */
static int g_boosted;

static uint32_t gpu_hz(uint32_t mhz) { return mhz == 460 ? 460800000u : mhz * 1000000u; }

static void apply(void) {
  if (g_have_cpu) {
    uint32_t hz = g_boosted ? 1785000000u : g_cpu_want ? g_cpu_want : g_cpu_stock;
    if (hz)
      clkrstSetClockRate(&g_cpu, hz);
  }
  if (g_have_gpu && g_gpu_want)
    clkrstSetClockRate(&g_gpu, g_gpu_want);
  if (g_have_ram && g_ram_want)
    clkrstSetClockRate(&g_ram, g_ram_want);
}

static void wants(void) {
  int ci = g_wb_cfg.cpu_mhz, gi = g_wb_cfg.gpu_mhz, ri = g_wb_cfg.ram_mhz;
  g_cpu_want = ci > 0 && ci < (int)(sizeof k_cpu_mhz / sizeof k_cpu_mhz[0]) ? k_cpu_mhz[ci] * 1000000u : 0;
  g_gpu_want = gi > 0 && gi < (int)(sizeof k_gpu_mhz / sizeof k_gpu_mhz[0]) ? gpu_hz(k_gpu_mhz[gi]) : 0;
  g_ram_want = ri > 0 && ri < (int)(sizeof k_ram_mhz / sizeof k_ram_mhz[0]) ? k_ram_mhz[ri] * 1000000u : 0;
}

/* dcr_boost_launch_begin: config.ini has been read. */
void port_perf_clocks(void) {
  if (hosversionBefore(8, 0, 0)) {
    debugPrintf("[clock] system older than 8.0.0: clocks left to the system\n");
    return;
  }
  Result rc = clkrstInitialize();
  if (R_FAILED(rc)) {
    debugPrintf("[clock] clkrst unavailable (0x%x): clocks left to the system\n", (unsigned)rc);
    return;
  }
  if (R_SUCCEEDED(clkrstOpenSession(&g_cpu, PcvModuleId_CpuBus, 3))) {
    g_have_cpu = 1;
    clkrstGetClockRate(&g_cpu, &g_cpu_stock);
  }
  if (R_SUCCEEDED(clkrstOpenSession(&g_gpu, PcvModuleId_GPU, 3))) {
    g_have_gpu = 1;
    clkrstGetClockRate(&g_gpu, &g_gpu_stock);
  }
  if (R_SUCCEEDED(clkrstOpenSession(&g_ram, PcvModuleId_EMC, 3))) {
    g_have_ram = 1;
    clkrstGetClockRate(&g_ram, &g_ram_stock);
  }
  wants();
  apply();
  uint32_t cpu = 0, gpu = 0, ram = 0;
  if (g_have_cpu)
    clkrstGetClockRate(&g_cpu, &cpu);
  if (g_have_gpu)
    clkrstGetClockRate(&g_gpu, &gpu);
  if (g_have_ram)
    clkrstGetClockRate(&g_ram, &ram);
  debugPrintf("[clock] CPU %u MHz (the system's %u), GPU %u MHz (the system's %u), RAM %u MHz (the system's "
              "%u); boosts: CPU only\n",
              cpu / 1000000, g_cpu_stock / 1000000, gpu / 1000000, g_gpu_stock / 1000000, ram / 1000000,
              g_ram_stock / 1000000);
}

/* The runtime's boost: the CPU at 1785 MHz while on, the GPU untouched. */
int port_cpu_boost_set(int on) {
  if (!g_have_cpu)
    return -1; /* the system's loading mode, as before */
  g_boosted = on;
  apply();
  return 1;
}

int wb_clock_owned(void) { return g_have_cpu; }

/* The settings screen changed cpu_mhz / gpu_mhz: the new clocks. */
void wb_clock_reconfigure(void) {
  uint32_t gpu_before = g_gpu_want, ram_before = g_ram_want;
  wants();
  if (g_have_gpu && gpu_before && !g_gpu_want && g_gpu_stock)
    clkrstSetClockRate(&g_gpu, g_gpu_stock); /* back to the console's */
  if (g_have_ram && ram_before && !g_ram_want && g_ram_stock)
    clkrstSetClockRate(&g_ram, g_ram_stock);
  apply();
}

/* Back from the HOME menu / sleep. */
void wb_clock_resume(void) {
  if (g_have_cpu || g_have_gpu || g_have_ram)
    apply();
}

/* Leaving: the console's clocks back. */
void wb_clock_restore(void) {
  if (g_have_cpu && g_cpu_stock)
    clkrstSetClockRate(&g_cpu, g_cpu_stock);
  if (g_have_gpu && g_gpu_stock && g_gpu_want)
    clkrstSetClockRate(&g_gpu, g_gpu_stock);
  if (g_have_ram && g_ram_stock && g_ram_want)
    clkrstSetClockRate(&g_ram, g_ram_stock);
}
