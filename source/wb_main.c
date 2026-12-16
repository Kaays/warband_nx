/* wb_main.c -- Mount & Blade: Warband on android32: from the player's APK to
 * the game's NativeActivity.
 *
 * port_load: the runtime has found the APK (by its package) in the game
 *   folder. The setup unpacks lib/armeabi-v7a/libfmodex.so and
 *   libMBExpMobile.so next to it (once; again only when the APK changes),
 *   checks the game's library is the 1.071 Tegra build (its CRC, from the
 *   setup's stamp), and extracts the two OBBs (FAT images) into obb/main and
 *   obb/patch (wb_obb.c). Then FMOD Ex is mapped, then the game, which binds
 *   its FMOD imports to it.
 *
 * port_run: what Android does for a NativeActivity. The ANativeActivity is
 *   filled in (the VM, the activity object, its folders), the game's
 *   ANativeActivity_onCreate (android_native_app_glue) starts android_main on
 *   its own thread, and the lifecycle follows: onStart, onResume, the window
 *   (libnx's default NWindow, which the runtime's EGL takes as the
 *   ANativeWindow), the input queue (wb_input.c), focus. The game makes its
 *   own EGL context on its thread and draws there.
 *   The main thread stays Android's UI thread: HOME / sleep (onPause and
 *   focus out, back on return), the touch screen and the controllers into
 *   the input queue, and the main looper's callbacks.
 * MIT.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <unistd.h>

#include "dcr_path.h"
#include "dcr_setup.h"
#include "error.h"
#include "jni.h"
#include "port_config.h"
#include "rt_applet.h"
#include "rt_boot.h"
#include "dcr_boost.h"
#include "rt_window.h"
#include "gl_layer.h"
#include "so_util.h"
#include "util.h"
#include "watchdog.h"

#include "wb.h"

so_module g_wb_mod;
so_module g_fmod_mod;

/* android_ndk.c: the main (UI) thread's looper, for its callbacks. */
void dcr_looper_run_main(int timeout_ms);

/* The watchdog's frame count: the game's presented frames (it draws on its
 * own thread, so a stop there is what a hang report should catch). */
uint64_t dcr_boot_frames(void) { return dcr_gl_frames(); }

/* ---------------------------------------------------------------- setup */
static const char *const k_libs[] = {WB_FMOD_LIB, WB_LIB};

/* After the APK is closed: the OBBs, which return at once once extracted. */
static const RtSetupStep k_steps[] = {
    {"video", RT_STEP_WITH_ZIP, 150, 170, wb_setup_video},
    {"obb", RT_STEP_AFTER_ZIP, 170, 1000, wb_setup_obb},
};

const RtSetupPlan port_setup_plan = {
    .libs = k_libs,
    .nlibs = 2,
    .apk_requirement = "Mount & Blade: Warband " WB_VERSION " (" PORT_PACKAGE ") for armeabi-v7a",
    .libs_p0 = 0,
    .libs_p1 = 150,
    .steps = k_steps,
    .nsteps = sizeof k_steps / sizeof k_steps[0],
};

const char *port_apk_help(void) {
  return "Copy the APK of your own Mount & Blade: Warband " WB_VERSION " (NVIDIA Tegra build)\n"
         "to /switch/" PORT_NAME "/ (any name), and its two OBB files, as they are,\n"
         "to /switch/" PORT_NAME "/obb/:\n"
         "  " WB_OBB_MAIN "\n"
         "  " WB_OBB_PATCH;
}

void *wb_game_base(void) { return g_wb_mod.load_virtbase; }

static void load_module(so_module *mod, const char *lib) {
  char path[DCR_PATH_MAX];
  rt_root_path(path, sizeof path, lib);
  if (so_load(mod, path, NULL, PORT_SO_REGION_BYTES) != 0)
    fatal_error("Could not load %s.", path);
  so_relocate(mod);
  int missing = so_resolve(mod, NULL, 0, 1);
  if (missing)
    debugPrintf("[wb] %s: %d import(s) left unresolved\n", lib, missing);
  so_fix_kuser_helpers(mod);
  so_finalize(mod);
  debugPrintf("[wb] %s mapped at %p\n", lib, mod->load_virtbase);
}

/* The game's language. The engine ignores Android's locale: initialize_stuff
 * calls Language_Manager::set_language("en", false) and nothing else ever
 * sets it (language.txt is written by set_language(.., true), never read).
 * Its "en" is a GOT-relative string offset in the literal pool; pointing it
 * at our own string makes the call load config.ini's language. */
#define WB_LANG_LITERAL 0x2564cc /* initialize_stuff: the "en" offset's pool word */
#define WB_GOT          0x3d7128 /* the base that offset is added to */
#define WB_LANG_EN      0x003a3630u /* where that "en" is: pool word + GOT */

static void set_game_language(void) {
  static char lang[8];
  const char *want = g_wb_cfg.lang ? g_wb_cfg.lang : "en";
  uintptr_t base = (uintptr_t)g_wb_mod.load_virtbase;
  uint32_t *word = (uint32_t *)(base + WB_LANG_LITERAL);
  if (*word + WB_GOT != WB_LANG_EN) {
    debugPrintf("[wb] language: initialize_stuff's \"en\" is not where expected (0x%08x); left English\n",
                (unsigned)*word);
    return;
  }
  if (!strcmp(want, "en"))
    return;
  strncpy(lang, want, sizeof lang - 1);
  uint32_t v = (uint32_t)((uintptr_t)lang - (base + WB_GOT));
  if (so_patch_code(word, &v, sizeof v) != 0) {
    debugPrintf("[wb] language: could not patch the game's start-up language\n");
    return;
  }
  debugPrintf("[wb] language: the game starts in \"%s\"\n", lang);
}

/* The frame limiter. CD3DApplication::Render3DEnvironment waits out the
 * rest of a short frame by spinning: while the time since the frame began
 * is under its minimum, DXUtil_Timer(TIMER_GETELAPSEDTIME) again and again
 * (0xcbd4c..0xcbd88; no sleep). Hardware 2026-12-13 ([prof]): that loop and
 * the clock reads under it were ~2/3 of the busiest thread's time -- a core
 * kept busy doing nothing, at the priority of the threads it shares the
 * cores with (the GL thread, FMOD's). The loop's call goes, through a stub
 * in get_unicode_char (an export nothing calls), to wb_frame_wait (0.5 ms
 * asleep) and then to DXUtil_Timer as before. */
#define WB_SPIN_CALL   0xcbd6cu /* bl DXUtil_Timer, in the spin */
#define WB_DXTIMER     0xcc8d0u /* DXUtil_Timer(TIMER_COMMAND) */
#define WB_STUB_AT     0x25471cu /* get_unicode_char: never called */

static volatile uint32_t g_spin_waits;

/* The game's application object comes in (r4 in the loop): its minimum
 * frame time, a float at +16, is 1 / max_framerate (initialize_stuff,
 * 0x256454: the game's 30), and the loop reads it again on every turn.
 * The screen is vsynced at 60 Hz (swap interval 1), so a frame is shown for
 * a whole number of 16.7 ms refreshes, and a limit of exactly 33.3 ms (or
 * 16.7) puts a frame now and then just past its refresh: that one stays 50
 * ms (33.3) -- the game seeming to slow down for a moment while the FPS
 * counter's average stays at 30 (or shows 59). So the limit is set under
 * the refreshes and vsync rounds it up to them:
 *   [display] fps_limit = 30: 31 ms -> every frame on the second refresh;
 *   [display] fps_limit = 60: none  -> vsync alone, every refresh. */
#define WB_APP_MIN_FRAME 16

void wb_frame_wait(void *app) {
  g_spin_waits++;
  if (app) {
    volatile float *min = (volatile float *)((char *)app + WB_APP_MIN_FRAME);
    const float target = g_wb_cfg.fps_limit == 60 ? 0.0f : 0.031f;
    if (*min > target + 1e-5f) {
      static int told;
      if (!told++)
        debugPrintf("[wb] frame limiter: the game's %.1f ms -> %.1f ms (%d fps on the 60 Hz vsync)\n",
                    (double)(*min * 1000.0f), (double)(target * 1000.0f), g_wb_cfg.fps_limit == 60 ? 60 : 30);
      *min = target;
      return; /* the loop looks again at once */
    }
  }
  svcSleepThread(500000);
}

static uint32_t arm_branch(uint32_t from, uint32_t to, int link) {
  return (link ? 0xEB000000u : 0xEA000000u) | (((to - (from + 8)) >> 2) & 0x00FFFFFFu);
}

static void patch_frame_limiter(void) {
  uintptr_t base = (uintptr_t)g_wb_mod.load_virtbase;
  uint32_t *call = (uint32_t *)(base + WB_SPIN_CALL), *stub = (uint32_t *)(base + WB_STUB_AT);
  if (*call != arm_branch(WB_SPIN_CALL, WB_DXTIMER, 1) || *stub != 0xE92D41F0u) {
    debugPrintf("[wb] frame limiter: code not as expected (0x%08x 0x%08x); left spinning\n", (unsigned)*call,
                (unsigned)*stub);
    return;
  }
  /* 7 words: the map's fast-forward stub starts 32 bytes in (wb_keys.c). */
  uint32_t code[7] = {
      0xE92D4001u,                                       /* push {r0, lr} */
      0xE1A00004u,                                       /* mov  r0, r4 (the application) */
      0xE59FC008u,                                       /* ldr  r12, [pc, #8] */
      0xE12FFF3Cu,                                       /* blx  r12 (wb_frame_wait) */
      0xE8BD4001u,                                       /* pop  {r0, lr} */
      arm_branch(WB_STUB_AT + 20, WB_DXTIMER, 0),        /* b    DXUtil_Timer */
      (uint32_t)(uintptr_t)wb_frame_wait,
  };
  _Static_assert(sizeof code <= 0x20, "the frame limiter's stub runs into the map's");
  uint32_t bl = arm_branch(WB_SPIN_CALL, WB_STUB_AT, 1);
  if (so_patch_code(stub, code, sizeof code) || so_patch_code(call, &bl, sizeof bl)) {
    debugPrintf("[wb] frame limiter: patch failed; left spinning\n");
    return;
  }
  debugPrintf("[wb] frame limiter: sleeps instead of spinning; limit %d fps\n", g_wb_cfg.fps_limit == 60 ? 60 : 30);
}

/* The shadow map's build (rglShadowmap::build_shadows_HLSL: a fresh area of
 * a scene, the camera moved far) renders its four passes and calls
 * eglSwapBuffers after each -- on the Tegra build a way to push the GPU's
 * work out, here four extra presents of a half-made back buffer: frames of
 * the scene without the interface, from where the passes left the camera,
 * between the real ones. Hardware 2026-12-13 (videos, riding around a
 * battlefield): the view jumping for an instant, "the ground moving". The
 * four calls are taken out; the frame's own swap presents as before. */
#define WB_EGL_SWAP_PLT 0x51814u
static const uint32_t k_shadow_swaps[] = {0x25b354u, 0x25b3a4u, 0x25b3f0u, 0x25b440u};

static void patch_shadow_swaps(void) {
  uintptr_t base = (uintptr_t)g_wb_mod.load_virtbase;
  unsigned n = sizeof k_shadow_swaps / sizeof k_shadow_swaps[0];
  for (unsigned i = 0; i < n; i++)
    if (*(uint32_t *)(base + k_shadow_swaps[i]) != arm_branch(k_shadow_swaps[i], WB_EGL_SWAP_PLT, 1)) {
      debugPrintf("[wb] shadow swaps: code not as expected at 0x%x; left as is\n", (unsigned)k_shadow_swaps[i]);
      return;
    }
  const uint32_t nop = 0xE320F000u;
  for (unsigned i = 0; i < n; i++)
    if (so_patch_code((void *)(base + k_shadow_swaps[i]), &nop, sizeof nop)) {
      debugPrintf("[wb] shadow swaps: patch failed\n");
      return;
    }
  debugPrintf("[wb] shadow map: its %u extra eglSwapBuffers taken out\n", n);
}

int port_load(const char *apk) {
  if (wb_menu_run()) { /* the settings screen; 1: quit */
    wb_clock_restore();
    return 1;
  }
  dcr_setup_from_apk(apk);
  wb_gamepad_prepare(); /* the Controls tab's picture, before the game opens it */

  unsigned long crc = 0, size = 0;
  if (rt_setup_stamp_get(WB_LIB, &crc, &size) && (crc != WB_LIB_CRC32 || size != WB_LIB_SIZE))
    fatal_error("This APK's %s is not the one from Warband %s (NVIDIA Tegra build)\n"
                "(CRC %08lx, %lu bytes; this port needs %08lx, %lu bytes).\n\n%s",
                WB_LIB, WB_VERSION, crc, size, WB_LIB_CRC32, WB_LIB_SIZE, port_apk_help());

  load_module(&g_fmod_mod, WB_FMOD_LIB);
  load_module(&g_wb_mod, WB_LIB);
  set_game_language();
  patch_frame_limiter();
  patch_shadow_swaps();
  wb_keys_patch_map_tick();
  return 0;
}

/* ---------------------------------------------------------------- activity
 * <android/native_activity.h>, 32-bit. */
typedef struct ANativeActivity ANativeActivity;
typedef struct {
  void (*onStart)(ANativeActivity *);
  void (*onResume)(ANativeActivity *);
  void *(*onSaveInstanceState)(ANativeActivity *, size_t *out_size);
  void (*onPause)(ANativeActivity *);
  void (*onStop)(ANativeActivity *);
  void (*onDestroy)(ANativeActivity *);
  void (*onWindowFocusChanged)(ANativeActivity *, int has_focus);
  void (*onNativeWindowCreated)(ANativeActivity *, void *window);
  void (*onNativeWindowResized)(ANativeActivity *, void *window);
  void (*onNativeWindowRedrawNeeded)(ANativeActivity *, void *window);
  void (*onNativeWindowDestroyed)(ANativeActivity *, void *window);
  void (*onInputQueueCreated)(ANativeActivity *, void *queue);
  void (*onInputQueueDestroyed)(ANativeActivity *, void *queue);
  void (*onContentRectChanged)(ANativeActivity *, const void *rect);
  void (*onConfigurationChanged)(ANativeActivity *);
  void (*onLowMemory)(ANativeActivity *);
} ANativeActivityCallbacks;

struct ANativeActivity {
  ANativeActivityCallbacks *callbacks;
  void *vm;
  void *env;
  void *clazz;
  const char *internalDataPath;
  const char *externalDataPath;
  int32_t sdkVersion;
  void *instance;
  void *assetManager;
  const char *obbPath;
};

typedef void (*on_create_fn)(ANativeActivity *, void *saved, size_t saved_size);

static ANativeActivityCallbacks g_cbs;
static ANativeActivity g_act;
static int g_asset_manager; /* any non-NULL AAssetManager*: the game only reads its configuration */
static volatile int g_started;

#define CB(name, ...)                                         \
  do {                                                        \
    if (g_cbs.name) {                                         \
      debugPrintf("[wb] activity " #name "\n");               \
      g_cbs.name(&g_act, ##__VA_ARGS__);                      \
    }                                                         \
  } while (0)

/* HOME / sleep: as Android pauses an activity that leaves the screen. */
void port_focus_lost(void) {
  if (!g_started)
    return;
  CB(onWindowFocusChanged, 0);
  CB(onPause);
}

void port_focus_gained(void) {
  wb_clock_resume();
  if (!g_started)
    return;
  CB(onResume);
  CB(onWindowFocusChanged, 1);
}

void wb_leave(const char *why) {
  debugPrintf("[wb] leaving: %s\n", why);
  wb_saltynx_stop();
  wb_clock_restore();
  rt_request_exit();
  log_flush_ring();
  _exit(0);
}

/* ANativeActivity_finish (the game's quit): the process ends at once, as a
 * finished activity's would; the game's own shutdown is not needed. */
void b_ANativeActivity_finish(ANativeActivity *a) {
  (void)a;
  wb_leave("ANativeActivity_finish");
}

void port_run(void) {
  jni_init();
  so_execute_init_array(&g_fmod_mod);
  so_execute_init_array(&g_wb_mod);
  wb_input_init();

  on_create_fn on_create = (on_create_fn)so_try_find_addr_rx(&g_wb_mod, "ANativeActivity_onCreate");
  if (!on_create)
    fatal_error("%s has no ANativeActivity_onCreate: not the %s build?", WB_LIB, WB_VERSION);

  g_act.callbacks = &g_cbs;
  g_act.vm = g_jni_vm;
  g_act.env = g_jni_env;
  g_act.clazz = wb_activity();
  g_act.internalDataPath = "/data/data/" PORT_PACKAGE "/files";
  g_act.externalDataPath = "/sdcard/Android/data/" PORT_PACKAGE "/files";
  g_act.sdkVersion = 16;
  g_act.instance = NULL;
  g_act.assetManager = &g_asset_manager;
  g_act.obbPath = "/sdcard/Android/obb/" PORT_PACKAGE;

  int w = 1280, h = 720;
  dcr_window_size(&w, &h);
  debugPrintf("[wb] ANativeActivity_onCreate (window %dx%d)\n", w, h);
  on_create(&g_act, NULL, 0);
  CB(onStart);
  CB(onResume);
  CB(onNativeWindowCreated, (void *)nwindowGetDefault());
  CB(onInputQueueCreated, wb_input_queue());
  CB(onWindowFocusChanged, 1);
  g_started = 1;
  /* a stop in the frames: every thread's pc and stack in debug.log after
   * 10, 40 and 100 s (watchdog.c) */
  dcr_watchdog_start();

  wb_prof_start();
  wb_saltynx_start();
  debugPrintf("[wb] UI loop\n");
  while (!rt_exit_requested() && appletMainLoop()) {
    rt_applet_poll();
    if (!rt_focused()) {
      svcSleepThread(50000000LL);
      continue;
    }
    wb_input_poll();
    wb_gltrace_poll();
    wb_mem_report(0);
    wb_perf_poll();
    if (wb_clock_owned())
      dcr_boost_poll(); /* long frames: the CPU at 1785 (the GPU untouched) */
    dcr_looper_run_main(8); /* the main looper's callbacks; also the pace (~120 polls a second) */
  }
  rt_applet_stop();
  wb_leave("the program is closing");
}
