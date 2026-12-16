/* wb.h -- Mount & Blade: Warband on android32: what the port's files share.
 * MIT. */
#ifndef WB_H
#define WB_H

#include <stdint.h>

#include "dcr_setup.h"
#include "port_config.h"
#include "so_util.h"

extern so_module g_wb_mod;   /* libMBExpMobile.so */
extern so_module g_fmod_mod; /* libfmodex.so */

/* ---------------------------------------------------------- config.ini */
typedef struct {
  int touch;          /* the touch screen reaches the game */
  int obb_keep;       /* 0: after the OBBs are extracted, each is emptied */
  const char *lang;   /* the game's language folder: en, de, tr... */
  int invert_y;       /* right stick up/down inverted */
  int gl_trace;       /* [debug] gl_trace: 0 off, 1 frames, 2 draws (wb_gltrace.c) */
  int cpu_mhz;        /* [performance] cpu_mhz: index, 0 = the system's (wb_clock.c) */
  int gpu_mhz;        /* [performance] gpu_mhz: index, 0 = the system's */
  int ram_mhz;        /* [performance] ram_mhz: index, 0 = the system's */
  int profile;        /* [debug] profile (wb_prof.c) */
  int intro_video;    /* [display] intro_video (wb_video.c) */
  int button_layout;  /* [controls] button_layout: 0 port (B jump, A drop), 1 the game's */
  int saltynx;        /* [display] saltynx: frame rate to SaltyNX (wb_saltynx.c) */
  int map_fast;       /* [controls] map_fast_forward: the map's time x this with ZL+ZR (0 off) */
  int fps_limit;      /* [display] fps_limit: 30 (the game's own) or 60 (wb_main.c's frame limiter) */
} WbConfig;
extern WbConfig g_wb_cfg;

/* ---------------------------------------------------------- wb_main.c */
/* The activity object (com/taleworlds/mbwarband/MBNativeActivity). */
void *wb_activity(void);
/* The game asked to leave (ANativeActivity_finish, android_main returned). */
void wb_leave(const char *why);
/* Where libMBExpMobile.so is mapped (for logged addresses). */
void *wb_game_base(void);

/* ---------------------------------------------------------- wb_input.c */
/* The AInputQueue the activity hands the game (onInputQueueCreated). */
void *wb_input_queue(void);
void wb_input_init(void);
/* On the UI (main) thread, once per pass: touch and controllers into the
 * queue as Android input events. */
void wb_input_poll(void);
/* The main menu is up (the game read is_licensed): input goes to the game
 * from now on. Before it the game's input structures may not exist yet
 * (hardware 2026-12-12: a crash in android_handle_input at the black start
 * screen). */
void wb_input_set_ready(void);
/* MBNativeActivity.show_soft_keyboard / hide_soft_keyboard (any thread):
 * the console's keyboard opens on the UI thread, and what is typed reaches
 * the game as keyboard key presses. */
void wb_input_show_keyboard(void);
void wb_input_hide_keyboard(void);

/* ---------------------------------------------------------- wb_gltrace.c */
/* [debug] gl_trace: around each eglSwapBuffers (wb_gl.c), and the UI
 * thread's check for a GL call stuck on the GPU. */
void wb_gltrace_before_swap(void);
void wb_gltrace_after_swap(uint32_t frame);
void wb_gltrace_poll(void);
uintptr_t wb_gltrace_wrap(const char *name, uintptr_t real); /* 0: not wrapped */
void wb_gltrace_note_source(unsigned shader, const char *src);

/* ---------------------------------------------------------- wb_clock.c */
int wb_clock_owned(void);   /* 1: the CPU clock is ours (clkrst) */
/* After the settings screen: cpu_mhz / gpu_mhz again. */
void wb_clock_reconfigure(void);
void wb_clock_resume(void); /* back from HOME/sleep: the clocks again */
void wb_clock_restore(void); /* leaving: the system's clocks */

/* ---------------------------------------------------------- wb_prof.c */
void wb_prof_start(void); /* [debug] profile: the sampler thread */

/* ---------------------------------------------------------- wb_fps.c */
void wb_perf_poll(void); /* the UI thread: [perf] low frame-rate stretches, [cpu] each minute */

/* ---------------------------------------------------------- wb_libc.c */
/* [mem] the game's allocations and the heap's top (every 60 s when they
 * changed; force: now). Cheap: no mallinfo(). */
void wb_mem_report(int force);

/* ---------------------------------------------------------- wb_lang.c */
/* fopen of the game: the interface's language file it opens first becomes
 * that file plus the module's own text files (NULL: open path as asked). */
const char *wb_lang_redirect(const char *path, const char *mode);

/* ---------------------------------------------------------- wb_video.c */
/* Setup step: res/raw/mf_tegra.mp4 out of the APK to videos/, once. */
void wb_setup_video(RtSetupCtx *ctx);
/* MBNativeActivity.play_intro_video: noted; it starts at the GL thread's
 * next wrapped call. */
void wb_video_request(void);
/* On the GL thread, from the game's swap: the film's current picture over
 * the game's frame while it plays. */
void wb_video_at_swap(void);
/* On the GL thread, from the game's other wrapped GL calls (shaders,
 * uploads): a due picture shown between them. */
void wb_video_poll(void);
/* The film or the spinner still running (wb_gl.c presents every swap then). */
int wb_video_busy(void);

/* wb_input.c: ZL + ZR held (the UI thread's last poll). */
extern volatile int g_wb_map_fast;

/* ---------------------------------------------------------- wb_keys.c */
/* The battle buttons moved (A drops the weapon, B jumps, X uses, Y kicks)
 * unless [controls] button_layout = game; only actions still on the game's
 * defaults move. Once the game's controls are loaded (the main menu). */
void wb_keys_apply(void);
/* port_load: Map_window::check's Game::tick call through wb_map_tick, which
 * runs the map's time [controls] map_fast_forward times as fast while ZL
 * and ZR are held. */
void wb_keys_patch_map_tick(void);

/* ---------------------------------------------------------- wb_saltynx.c */
/* Status Monitor's FPS counter: the frames reported to SaltyNX. */
void wb_saltynx_start(void);
void wb_saltynx_stop(void);
void wb_saltynx_frame(void); /* port_gl_after_swap */

/* ---------------------------------------------------------- wb_menu.c */
/* The settings screen on the boot console, before setup (port_load). 1: the
 * player chose to quit. */
int wb_menu_run(void);

/* ---------------------------------------------------------- wb_obb.c */
/* Setup step: each OBB (a FAT image) extracted into its folder, once. */
void wb_setup_obb(RtSetupCtx *ctx);
/* "/sdcard/Android/obb/<pkg>/main" or ".../patch": the mount point the game
 * is told about (an Android path the runtime turns into the folder). */
const char *wb_obb_mount_path(int patch);

/* ---------------------------------------------------------- wb_fat.c */
/* Every file of the FAT image `img` written under `dst` (made as needed),
 * the bar moving p0..p1 by bytes. *bytes (when not NULL) gets the total
 * written. 0 on success; -1 with the reason in the log. */
int wb_fat_extract(const char *img, const char *dst, const char *what, int p0, int p1, uint64_t *bytes);

/* wb_gamepad.c: the Options > Controls picture (a Switch Lite) */
void wb_gamepad_prepare(void);

#endif /* WB_H */
