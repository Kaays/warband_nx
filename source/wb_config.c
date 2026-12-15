/* wb_config.c -- config.ini for Warband (the runtime's INI engine, rt_cfg.c,
 * reads and writes it; this is the table). MIT. */
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "rt_cfg.h"
#include "util.h"

#include "wb.h"

/* android_ndk.c: what AConfiguration tells the game (its language). */
void dcr_config_locale(const char *lang, const char *country, int density);

WbConfig g_wb_cfg = {.touch = 1, .obb_keep = 1, .lang = "en", .invert_y = 0, .cpu_mhz = 0,
                     .intro_video = 1, .map_fast = 4, .saltynx = 1, .fps_limit = 30};

static int g_boost = 1;
static int g_lang = 0; /* index into k_langs */

/* The languages the game has text for (languages/ in the OBBs, and the
 * module's own under Modules/Native/languages/): English (and its UK
 * spelling), German, French, Spanish, Polish, Czech, Hungarian, Turkish.
 * (The OBBs also hold Japanese and Chinese; hardware 2026-12-13: their
 * glyphs come out broken, so they are not offered.) A new config.ini, or
 * one from an earlier build whose value is not in the list ("auto", ja,
 * cns, cnt), starts with the console's language when it is one of them, else
 * English. */
#define LANG_CHOICES "en,engb,de,fr,es,pl,cz,hu,tr"
static const char *const k_langs[] = {"en", "engb", "de", "fr", "es", "pl", "cz", "hu", "tr"};
/* what AConfiguration tells the game for each: language, country */
static const char *const k_locale[][2] = {{"en", "US"}, {"en", "GB"}, {"de", "DE"}, {"fr", "FR"}, {"es", "ES"},
                                          {"pl", "PL"}, {"cs", "CZ"}, {"hu", "HU"}, {"tr", "TR"}};
#define BUTTON_CHOICES "port,game"

static const char *system_lang(void) {
  u64 code = 0;
  SetLanguage l;
  const char *r = "en";
  if (R_FAILED(setInitialize()))
    return r;
  if (R_SUCCEEDED(setGetSystemLanguage(&code)) && R_SUCCEEDED(setMakeLanguage(code, &l))) {
    switch (l) {
    case SetLanguage_ENGB: r = "engb"; break;
    case SetLanguage_FR: case SetLanguage_FRCA: r = "fr"; break;
    case SetLanguage_DE: r = "de"; break;
    case SetLanguage_ES: case SetLanguage_ES419: r = "es"; break;
    default: break;
    }
  }
  setExit();
  return r;
}

static const CfgOpt k_opts[] = {
    CFG_ROW_RESOLUTION("auto",
                       "Rendering resolution: auto (1080 if docked when the game starts, 720 in\n"
                       "# handheld), 1080 or 720."),
    {"display", "fps_limit", "30",
     "The frame rate's limit: 30 (the game's own) or 60. 60 is smoother where the\n"
     "# console keeps up; big battles and the world map may not, and then dip.",
     CFG_INT, "30,60", &g_wb_cfg.fps_limit, 0, 0, 0, 0},
    {"display", "saltynx", "true",
     "Report the frame rate to SaltyNX, for Status Monitor's FPS counter (nothing\n"
     "# happens without SaltyNX).",
     CFG_BOOL, NULL, &g_wb_cfg.saltynx, 0, 0, 0, 0},
    {"display", "intro_video", "true",
     "The intro video at start (+, A or B skips it).",
     CFG_BOOL, NULL, &g_wb_cfg.intro_video, 0, 0, 0, 0},
    {"game", "language", "en",
     "The game's language: en, engb (English, UK), de, fr, es, pl, cz, hu or tr.",
     CFG_CHOICE, LANG_CHOICES, &g_lang, 0, 0, 0, 0},
    {"game", "keep_obb_files", "true",
     "Keep the two OBB files after the first start has extracted them (to\n"
     "# obb/main and obb/patch). false: each is emptied once extracted, which\n"
     "# frees about 800 MB; copy them again only to extract them again.",
     CFG_BOOL, NULL, &g_wb_cfg.obb_keep, 0, 0, 0, 0},
    {"controls", "invert_y", "false",
     "Invert the right stick's up/down.",
     CFG_BOOL, NULL, &g_wb_cfg.invert_y, 0, 0, 0, 0},
    {"controls", "button_layout", "port",
     "Battle buttons. port: A drops the weapon, B jumps, X uses, Y kicks.\n"
     "# game: the game's own (A jumps, B drops the weapon, Y uses, X kicks).\n"
     "# Buttons rebound in the game's controls menu stay as they are.",
     CFG_CHOICE, BUTTON_CHOICES, &g_wb_cfg.button_layout, 0, 0, 0, 0},
    {"controls", "map_fast_forward", "4",
     "On the world map, ZL + ZR held together run time this many times as fast\n"
     "# (like Ctrl+Space on the PC): off, 2, 3, 4, 6 or 8.",
     CFG_INT, "off,2,3,4,6,8", &g_wb_cfg.map_fast, 0, 0, 0, 0},
    {"controls", "touch_screen", "true",
     "The touch screen works in handheld.",
     CFG_BOOL, NULL, &g_wb_cfg.touch, 0, 0, 0, 0},
    {"launcher", "show_menu", "true",
     "The settings screen before the game starts. false: the game starts at once\n"
     "# (hold L or R while it starts to open the screen).",
     CFG_BOOL, NULL, NULL, 0, 0, 0, 0},
    CFG_ROW_BOOST("CPU at 1785 MHz while the game loads (frames over 50 ms), normal otherwise.",
                  &g_boost),
    CFG_ROW_GL_SELFTEST(NULL),
    CFG_ROW_BOOT_LOG("Show the start-up log on screen.", NULL),
    {"performance", "cpu_mhz", "stock",
     "CPU clock while the game runs: stock (the console's 1020), 1224, 1428,\n"
     "# 1581 or 1785. The port is made for stock; higher only if you want it.",
     CFG_CHOICE, "stock,1224,1428,1581,1785", &g_wb_cfg.cpu_mhz, 0, 0, 0, 0},
    {"performance", "gpu_mhz", "stock",
     "GPU clock: stock (the console's: 307 in handheld), 384 or 460.",
     CFG_CHOICE, "stock,384,460", &g_wb_cfg.gpu_mhz, 0, 0, 0, 0},
    {"performance", "ram_mhz", "stock",
     "RAM clock: stock (the console's: 1331 in handheld, 1600 docked) or 1600.",
     CFG_CHOICE, "stock,1600", &g_wb_cfg.ram_mhz, 0, 0, 0, 0},
    {"debug", "profile", "false",
     "For performance reports: where the game's busy threads spend their CPU,\n"
     "# in debug.log every 30 s ([prof] lines).",
     CFG_BOOL, NULL, &g_wb_cfg.profile, 0, 0, 0, 0},
    {"debug", "gl_trace", "off",
     "For bug reports: what the GPU was given when a frame stalls. frames: a\n"
     "# frame whose swap takes over a second is listed in debug.log. draws: also\n"
     "# every draw waits for the GPU and one over 100 ms is logged (slow to play).\n"
     "# Shaders of the programs involved go to gltrace/.",
     CFG_CHOICE, "off,frames,draws", &g_wb_cfg.gl_trace, 0, 0, 0, 0},
    CFG_ROW_LOG_JNI("Write every Java call the game makes to debug.log (slow; for bug reports).",
                    NULL),
};

static void apply(void) {
  int nl = (int)(sizeof k_langs / sizeof k_langs[0]);
  int li = g_lang < 0 || g_lang >= nl ? 0 : g_lang;
  g_wb_cfg.lang = k_langs[li];
  dcr_config_locale(k_locale[li][0], k_locale[li][1], 0);
  debugPrintf("[config] resolution %s, language %s, keep OBBs %s, touch %s%s, boost %s%s\n",
              rt_config_get("display", "resolution"), g_wb_cfg.lang, g_wb_cfg.obb_keep ? "yes" : "no",
              g_wb_cfg.touch ? "on" : "off", g_wb_cfg.invert_y ? ", right stick inverted" : "",
              g_boost ? "on" : "off",
              g_wb_cfg.gl_trace == 2 ? ", gl_trace draws" : g_wb_cfg.gl_trace == 1 ? ", gl_trace frames" : "");
}

static const CfgTable k_table = {
    .opts = k_opts,
    .nopts = CFG_COUNT(k_opts),
    .migrate = NULL,
    .nmigrate = 0,
    .version = 1,
    .apply = apply,
};

/* A new config.ini: the console's language. */
void port_config_new_file(void) { rt_config_set("game", "language", system_lang()); }

void dcr_config_load(void) {
  rt_config_load(&k_table);
  /* an earlier build's "auto" (or anything not in the list) */
  char v[16], want[8];
  snprintf(v, sizeof v, "%s", rt_config_get("game", "language"));
  snprintf(want, sizeof want, "%s", system_lang());
  int known = 0;
  for (unsigned i = 0; i < sizeof k_langs / sizeof k_langs[0]; i++)
    known |= !strcmp(v, k_langs[i]);
  if (!known && rt_config_set("game", "language", want) == 0 && rt_config_save() == 0)
    debugPrintf("[config] language \"%s\" is not one of the list: %s (the console's) written\n", v, want);
}
