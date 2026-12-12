/* wb_prof.c -- [debug] profile: where the game's busy thread spends its CPU.
 *
 * Hardware 2026-12-12: at the console's 1020 MHz one game thread runs at
 * 95-98% of a core and is what limits the frame rate. The aim is the stock
 * clock, so its time is measured rather than bought: a sampler thread wakes
 * every millisecond, and each game thread that has run since its last look
 * is paused for an instant, its program counter read, and resumed. Every
 * 30 s the log gets, per busy thread, the functions it was found in (the
 * game's own by their exported names; the runtime, newlib and Mesa as
 * warband_nx+offset, read with warband_nx.elf). MIT. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "bionic_pthread.h"
#include "exc_handler.h"
#include "util.h"
#include "wb.h"

#define PERIOD_NS 1000000ll        /* a sample a millisecond */
#define REPORT_NS 30000000000ull   /* a report every 30 s */
#define SLOTS 8192                 /* distinct (thread, 16-byte code block) */
#define THREADS 16
#define TOP 24

typedef struct {
  uint64_t r[29];
  uint64_t fp, lr, sp, pc;
  uint32_t psr, _pad;
  uint8_t v[32][16];
  uint32_t fpcr, fpsr;
  uint64_t tpidr;
} KCtx;

static Result get_ctx(KCtx *ctx, Handle h) {
  register uint32_t r0 __asm__("r0") = (uint32_t)(uintptr_t)ctx;
  register uint32_t r1 __asm__("r1") = h;
  __asm__ volatile("svc 0x33" : "+r"(r0), "+r"(r1) : : "r2", "r3", "r12", "lr", "memory");
  return r0;
}

typedef struct {
  uint32_t key; /* pc >> 4, 0 = free */
  uint16_t tid;
  uint32_t n;
} Slot;

typedef struct {
  int tid;
  Handle h;
  uint64_t ticks; /* at the last look */
  uint32_t samples;
} Th;

static Slot g_slots[SLOTS];
static Th g_th[THREADS];
static int g_nth;
static uint32_t g_lost;
static Thread g_thread;

static Th *th_for(BThread *t) {
  for (int i = 0; i < g_nth; i++)
    if (g_th[i].tid == t->tid)
      return &g_th[i];
  if (g_nth >= THREADS)
    return NULL;
  Th *th = &g_th[g_nth++];
  th->tid = t->tid;
  th->h = t->handle;
  th->ticks = 0;
  th->samples = 0;
  return th;
}

static void count(int tid, uint32_t pc) {
  uint32_t key = pc >> 4;
  if (!key)
    return;
  uint32_t h = (key * 2654435761u ^ (uint32_t)tid * 40503u) & (SLOTS - 1);
  for (int i = 0; i < SLOTS; i++, h = (h + 1) & (SLOTS - 1)) {
    Slot *s = &g_slots[h];
    if (s->key == key && s->tid == tid) {
      s->n++;
      return;
    }
    if (!s->key) {
      s->key = key;
      s->tid = (uint16_t)tid;
      s->n = 1;
      return;
    }
  }
  g_lost++;
}

static void sample_one(BThread *t, void *arg) {
  (void)arg;
  if (t->handle == INVALID_HANDLE || t->finished || t->gc_paused)
    return;
  Th *th = th_for(t);
  if (!th)
    return;
  u64 ticks = 0;
  if (R_FAILED(svcGetInfo(&ticks, InfoType_ThreadTickCount, t->handle, TickCountInfo_Total)))
    return;
  if (ticks == th->ticks) /* has not run: waiting, nothing to count */
    return;
  th->ticks = ticks;
  b_pause_lock();
  int paused = R_SUCCEEDED(svcSetThreadActivity(t->handle, ThreadActivity_Paused));
  KCtx ctx;
  int ok = paused && R_SUCCEEDED(get_ctx(&ctx, t->handle));
  if (paused)
    svcSetThreadActivity(t->handle, ThreadActivity_Runnable);
  b_pause_unlock();
  if (ok) {
    th->samples++;
    count(t->tid, (uint32_t)ctx.pc);
  }
}

/* ------------------------------------------------------------- report */
typedef struct {
  char name[72];
  uint32_t n;
} Fn;
static Fn g_fn[512];

/* The name a code block is counted under: the game's function by its
 * exported symbol; anything else by its module and offset, to 256 bytes. */
static void fn_name(uint32_t pc, char *out, size_t cap) {
  char a[96];
  dcr_addr_name(pc, a, sizeof a);
  char *paren = strchr(a, '(');
  if (paren) {
    char *plus = strrchr(paren, '+');
    if (plus)
      *plus = 0;
    snprintf(out, cap, "%s", paren + 1);
    return;
  }
  char *plus = strstr(a, "+0x");
  if (plus) {
    unsigned long off = strtoul(plus + 3, NULL, 16) & ~0xFFul;
    *plus = 0;
    snprintf(out, cap, "%s+0x%lx", a, off);
    return;
  }
  snprintf(out, cap, "%s", a);
}

static void report(void) {
  for (int ti = 0; ti < g_nth; ti++) {
    Th *th = &g_th[ti];
    if (th->samples < 1000) /* under ~3% of the time: not a busy thread */
      continue;
    int nf = 0;
    for (int i = 0; i < SLOTS; i++) {
      Slot *s = &g_slots[i];
      if (!s->key || s->tid != th->tid)
        continue;
      char name[72];
      fn_name(s->key << 4, name, sizeof name);
      int j;
      for (j = 0; j < nf; j++)
        if (!strcmp(g_fn[j].name, name))
          break;
      if (j == nf) {
        if (nf >= (int)(sizeof g_fn / sizeof g_fn[0]))
          continue;
        snprintf(g_fn[nf].name, sizeof g_fn[nf].name, "%s", name);
        g_fn[nf++].n = 0;
      }
      g_fn[j].n += s->n;
    }
    debugPrintf("[prof] thread %d: %u samples; where it ran:\n", th->tid, (unsigned)th->samples);
    for (int k = 0; k < TOP && k < nf; k++) {
      int best = k;
      for (int j = k + 1; j < nf; j++)
        if (g_fn[j].n > g_fn[best].n)
          best = j;
      Fn tmp = g_fn[k];
      g_fn[k] = g_fn[best];
      g_fn[best] = tmp;
      unsigned pct10 = (unsigned)((uint64_t)g_fn[k].n * 1000 / th->samples);
      if (pct10 < 5)
        break;
      debugPrintf("[prof]   %2u.%u%%  %s\n", pct10 / 10, pct10 % 10, g_fn[k].name);
    }
  }
  if (g_lost)
    debugPrintf("[prof] (%u samples not counted: table full)\n", (unsigned)g_lost);
  memset(g_slots, 0, sizeof g_slots);
  for (int i = 0; i < g_nth; i++)
    g_th[i].samples = 0;
  g_lost = 0;
  log_flush_ring();
}

static void prof_main(void *arg) {
  (void)arg;
  uint64_t last = armTicksToNs(armGetSystemTick());
  for (;;) {
    svcSleepThread(PERIOD_NS);
    b_thread_foreach(sample_one, NULL);
    uint64_t now = armTicksToNs(armGetSystemTick());
    if (now - last >= REPORT_NS) {
      last = now;
      report();
    }
  }
}

void wb_prof_start(void) {
  if (!g_wb_cfg.profile)
    return;
  if (dcr_is_emulator()) { /* pausing a thread is not safe there (watchdog.c) */
    debugPrintf("[prof] not under an emulator\n");
    return;
  }
  if (R_FAILED(threadCreate(&g_thread, prof_main, NULL, NULL, 0x10000, 0x2B, -2)) ||
      R_FAILED(threadStart(&g_thread))) {
    debugPrintf("[prof] could not start the sampler\n");
    return;
  }
  debugPrintf("[prof] sampling the game's threads every 1 ms; a report every 30 s\n");
}
