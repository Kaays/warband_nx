/* wb_saltynx.c -- the frame rate for Status Monitor's FPS counter (SaltyNX).
 *
 * SaltyNX's NX-FPS counts a game's frames by hooking the graphics API's
 * present call where the game imports it from the system (nvn, EGL,
 * Vulkan). This program has Mesa linked in: there is no import to hook,
 * and Status Monitor shows no FPS. So the port reports its frames itself,
 * the way NX-FPS would from inside the game: it asks the SaltyNX
 * sysmodule (named port "SaltySD", older builds "InjectServ") for its
 * shared memory page (command 7) and a block in it for this process
 * (command 6), puts NX-FPS's magic at the start of the block, and keeps
 * the fields Status Monitor reads up to date: the FPS, the average, the
 * last ten frame times in system ticks, the frame count, the API
 * (2: OpenGL / GLES) and the resolution. Command 0 closes each request.
 * The protocol as NaGaa95's ports speak it (hl2_nx, Cemu-nx: SwitchSaltyNX).
 *
 * Without SaltyNX nothing answers and nothing changes: the port tries
 * again every few seconds. [display] saltynx = false: never tries. MIT. */
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <switch.h>

#include "rt_window.h"
#include "util.h"
#include "wb.h"

#define NXFPS_MAGIC 0x465053u /* "SPF" */
#define PAGE_SIZE 0x1000u
#define BLOCK_ALLOC 310u
#define API_GL 2

typedef struct {
  uint16_t width, height, calls;
} __attribute__((packed)) ResCalls;

/* NX-FPS's block, as Status Monitor reads it. */
typedef struct {
  uint32_t magic;
  uint8_t fps;
  float average;
  uint8_t active;
  uint8_t locked, mode, zero_sync, patch, api;
  uint32_t ticks[10];
  uint8_t buffers, set_buffers, active_buffers, set_active_buffers, display_sync;
  ResCalls render[8], viewport[8];
  uint8_t original_refresh, no_docked_60, suspend;
  uint8_t refresh;
  float read_speed;
  uint8_t locked_docked;
  uint64_t frame_number;
  int8_t expected_buffers;
} __attribute__((packed)) FpsBlock;

_Static_assert(sizeof(FpsBlock) == 174, "NX-FPS block size");
_Static_assert(offsetof(FpsBlock, api) == 14, "api");
_Static_assert(offsetof(FpsBlock, ticks) == 15, "ticks");
_Static_assert(offsetof(FpsBlock, render) == 60, "render");
_Static_assert(offsetof(FpsBlock, viewport) == 108, "viewport");
_Static_assert(offsetof(FpsBlock, frame_number) == 165, "frame_number");

static SharedMemory g_shm;
static uint8_t *g_page;
static volatile FpsBlock *g_block;
static Thread g_thread;
static volatile int g_running, g_stop;
static volatile uint64_t g_frames, g_prev_tick;
static volatile uint32_t g_ticks[10];

static volatile FpsBlock *find_block(void) {
  if (!g_page)
    return NULL;
  for (size_t off = 0; off + sizeof(FpsBlock) <= PAGE_SIZE; off += 4) {
    uint32_t v;
    memcpy(&v, g_page + off, sizeof v);
    if (v == NXFPS_MAGIC)
      return (volatile FpsBlock *)(g_page + off);
  }
  return NULL;
}

/* Why there is no counter, once per port and step (the log, not a flood:
 * this is tried every few seconds). 0xe01: no such port (no SaltyNX). */
static void note(unsigned port, const char *step, Result rc) {
  static unsigned seen[2];
  static const char *const steps[] = {"connect", "shared memory (7)", "map", "block (6)", "block offset"};
  unsigned bit = 0;
  for (unsigned k = 0; k < sizeof steps / sizeof *steps; k++)
    if (!strcmp(step, steps[k]))
      bit = 1u << k;
  if (seen[port] & bit)
    return;
  seen[port] |= bit;
  debugPrintf("[saltynx] %s: %s failed (0x%x)\n", port ? "InjectServ" : "SaltySD", step, (unsigned)rc);
}

static void attach(void) {
  static int told;
  if ((g_block = find_block()))
    return;
  /* No raising the session limit when it is full (hl2_nx does): that
   * syscall (0x7E) is privileged, outside this program's NPDM, and the
   * kernel ends the process for it (the hint says every syscall is there in
   * a 32-bit program). At the limit the connect below just fails. */
  static const char *const names[] = {"SaltySD", "InjectServ"};
  for (unsigned i = 0; i < 2 && !g_block; i++) {
    Handle h = INVALID_HANDLE;
    Result crc = svcConnectToNamedPort(&h, names[i]);
    if (R_FAILED(crc)) {
      note(i, "connect", crc);
      continue;
    }
    Service s;
    memset(&s, 0, sizeof s);
    s.session = h;
    if (!g_page) {
      Handle mem = INVALID_HANDLE;
      Result rc = serviceDispatch(&s, 7, .in_send_pid = true, .out_handle_attrs = {SfOutHandleAttr_HipcCopy},
                                  .out_handles = &mem);
      if (R_SUCCEEDED(rc)) {
        shmemLoadRemote(&g_shm, mem, PAGE_SIZE, Perm_Rw);
        Result mrc = shmemMap(&g_shm);
        if (R_SUCCEEDED(mrc))
          g_page = shmemGetAddr(&g_shm);
        else {
          note(i, "map", mrc);
          shmemClose(&g_shm);
        }
      } else
        note(i, "shared memory (7)", rc);
    }
    g_block = find_block();
    if (g_page && !g_block) {
      u64 size = BLOCK_ALLOC, off = 0;
      Result arc = serviceDispatchInOut(&s, 6, size, off, .in_send_pid = true);
      if (R_FAILED(arc))
        note(i, "block (6)", arc);
      else if (off > PAGE_SIZE - BLOCK_ALLOC || off % 4)
        note(i, "block offset", (Result)off);
      if (R_SUCCEEDED(arc) && off <= PAGE_SIZE - BLOCK_ALLOC && off % 4 == 0) {
        memset(g_page + off, 0, BLOCK_ALLOC);
        g_block = (volatile FpsBlock *)(g_page + off);
        g_block->magic = NXFPS_MAGIC;
      }
    }
    u64 zero = 0;
    serviceDispatchIn(&s, 0, zero, .in_send_pid = true);
    svcCloseHandle(h);
    if (g_block && !told++)
      debugPrintf("[saltynx] reporting the frame rate to SaltyNX (%s): Status Monitor's FPS counter works\n",
                  names[i]);
  }
}

static void publish(void) {
  volatile FpsBlock *b = g_block;
  if (!b || b->magic != NXFPS_MAGIC)
    return;
  uint64_t freq = armGetSystemTickFreq(), last = g_prev_tick;
  int recent = last && armGetSystemTick() - last < freq;
  uint64_t sum = 0;
  unsigned n = 0;
  for (int i = 0; i < 10; i++)
    if (g_ticks[i])
      sum += g_ticks[i], n++;
  float avg = recent && sum ? (float)((double)freq * n / (double)sum) : 0.0f;
  uint32_t fps = avg > 0 ? (uint32_t)(avg + 0.5f) : 0;
  b->fps = (uint8_t)(fps > 255 ? 255 : fps);
  b->average = avg;
  b->frame_number = g_frames;
  b->api = API_GL;
  uint32_t fallback = fps ? (uint32_t)(freq / fps) : (uint32_t)freq;
  for (int i = 0; i < 10; i++)
    b->ticks[i] = recent && g_ticks[i] ? g_ticks[i] : fallback;
  int w = 0, h = 0;
  dcr_window_size(&w, &h);
  uint16_t calls = (uint16_t)(fps < 1 ? 1 : fps > 65534 ? 65534 : fps);
  for (int i = 0; i < 8; i++)
    b->render[i].calls = b->viewport[i].calls = 0;
  if (w > 0 && h > 0) {
    b->render[0].width = b->viewport[0].width = (uint16_t)w;
    b->render[0].height = b->viewport[0].height = (uint16_t)h;
    b->render[0].calls = b->viewport[0].calls = calls;
  }
  b->active = g_frames != 0;
}

static void run(void *arg) {
  (void)arg;
  unsigned tries = 0;
  while (!g_stop) {
    /* every 1 s at first, every 10 s after a minute without an answer */
    if (!g_block || g_block->magic != NXFPS_MAGIC) {
      unsigned every = tries < 1200 ? 20 : 200;
      if (tries++ % every == 0)
        attach();
    }
    publish();
    svcSleepThread(50000000LL);
  }
  if (g_block && g_block->magic == NXFPS_MAGIC) {
    g_block->fps = 0;
    g_block->average = 0;
    g_block->active = 0;
  }
}

void wb_saltynx_start(void) {
  if (g_running)
    return;
  if (!g_wb_cfg.saltynx) {
    debugPrintf("[saltynx] off ([display] saltynx = false)\n");
    return;
  }
  debugPrintf("[saltynx] looking for SaltyNX\n");
  g_stop = 0;
  if (R_FAILED(threadCreate(&g_thread, run, NULL, NULL, 0x4000, 0x3B, -2)))
    return;
  svcSetThreadCoreMask(g_thread.handle, -1, 0x7);
  if (R_FAILED(threadStart(&g_thread))) {
    threadClose(&g_thread);
    return;
  }
  g_running = 1;
}

void wb_saltynx_stop(void) {
  if (!g_running)
    return;
  g_stop = 1;
  threadWaitForExit(&g_thread);
  threadClose(&g_thread);
  if (g_page)
    shmemClose(&g_shm);
  g_page = NULL;
  g_block = NULL;
  g_running = 0;
}

/* port_gl_after_swap: one of the game's frames reached the screen. */
void wb_saltynx_frame(void) {
  if (!g_running)
    return;
  uint64_t now = armGetSystemTick(), prev = g_prev_tick;
  g_prev_tick = now;
  uint64_t idx = g_frames++;
  if (prev && now > prev) {
    uint64_t d = now - prev;
    if (d >= armGetSystemTickFreq())
      memset((void *)g_ticks, 0, sizeof g_ticks);
    else
      g_ticks[idx % 10] = (uint32_t)d;
  }
}
