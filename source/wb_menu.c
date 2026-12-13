/* wb_menu.c -- the settings screen before the game starts.
 *
 * On the boot console (libnx's text console, 80 x 45, which owns the
 * window until the game's renderer takes it), at the start of port_load:
 * a list of config.ini's player-facing options, changed with the D-pad /
 * left stick and A, written back to config.ini (rt_config_set /
 * rt_config_save, the runtime's settings-screen API) when the game starts.
 * Everything runs after it as if the file had said so from the start (the
 * language patch, the clocks, the buttons, the window size).
 *
 * + or "Start the game": start. "Quit": back to the HOME menu.
 * [launcher] show_menu = false skips the screen; then L or R held while the
 * game starts opens it. The screen speaks English, or Turkish (ASCII: the
 * console's font has no Turkish letters) when the language is tr. MIT. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "rt_applet.h"
#include "rt_cfg.h"
#include "rt_pad.h"
#include "util.h"
#include "wb.h"

typedef struct {
  const char *section, *key;
  const char *label[2];  /* en, tr */
  const char *help[2];
  const char *values;    /* the choices as shown, '|' between, in the row's order; NULL: raw */
  const char *values_tr;
} MenuItem;

enum { EN, TR };

/* BOOL rows show these */
static const char *const k_onoff[2][2] = {{"Off", "On"}, {"Kapali", "Acik"}};

static const MenuItem k_items[] = {
    {"game", "language", {"Language", "Dil"},
     {"The game's language. Auto: the console's (English or German).",
      "Oyunun dili. Otomatik: konsolunki (Ingilizce ya da Almanca)."},
     "Auto|English|Deutsch|Turkish", "Otomatik|English|Deutsch|Turkce"},
    {"display", "resolution", {"Resolution", "Cozunurluk"},
     {"720, 1080, or auto: 1080 when docked at start, 720 in handheld.",
      "720, 1080 ya da otomatik: baslarken dock'taysa 1080, elde 720."},
     "720p|1080p|Auto", "720p|1080p|Otomatik"},
    {"display", "show_fps", {"FPS counter", "FPS sayaci"},
     {"Frames per second in the top-left corner.", "Sol ust kosede saniyedeki kare sayisi."}, NULL, NULL},
    {"display", "intro_video", {"Intro video", "Acilis videosu"},
     {"The NVIDIA intro at start (+, A or B skips it).", "Baslangictaki NVIDIA videosu (+, A ya da B gecer)."},
     NULL, NULL},
    {"controls", "button_layout", {"Battle buttons", "Savas tuslari"},
     {"Port: A drop, B jump, X use, Y kick. Game: A jump, B drop, X kick.",
      "Port: A birak, B zipla, X kullan, Y tekme. Oyun: A zipla, B birak, X tekme."},
     "Port (A drop, B jump)|Game (A jump, B drop)", "Port (A birak, B zipla)|Oyun (A zipla, B birak)"},
    {"controls", "map_fast_forward", {"Map: ZL+ZR speed", "Harita: ZL+ZR hizi"},
     {"On the world map, ZL + ZR held run time this many times as fast.",
      "Dunya haritasinda ZL + ZR basiliyken zaman bu kadar kat hizli akar."},
     "Off|x2|x3|x4|x6|x8", "Kapali|x2|x3|x4|x6|x8"},
    {"controls", "invert_y", {"Invert right stick Y", "Sag analog Y ters"},
     {"Camera up/down inverted.", "Kameranin yukari/asagi yonu ters."}, NULL, NULL},
    {"controls", "touch_screen", {"Touch screen", "Dokunmatik ekran"},
     {"Touch in handheld (some screens need it: no cursor).",
      "Elde dokunmatik (bazi ekranlar ister: imlec yok)."},
     NULL, NULL},
    {"performance", "cpu_mhz", {"CPU clock", "CPU hizi"},
     {"Stock is the console's 1020 MHz; the port is made for it.",
      "Stock konsolun 1020 MHz'i; port buna gore yapildi."},
     "Stock|1224 MHz|1428 MHz|1581 MHz|1785 MHz", "Stock|1224 MHz|1428 MHz|1581 MHz|1785 MHz"},
    {"performance", "gpu_mhz", {"GPU clock", "GPU hizi"},
     {"Stock is the console's (307 MHz in handheld).", "Stock konsolunki (elde 307 MHz)."},
     "Stock|384 MHz|460 MHz", "Stock|384 MHz|460 MHz"},
    {"performance", "boost_cpu_when_loading", {"CPU boost when loading", "Yuklemede CPU takviyesi"},
     {"1785 MHz only inside long frames (loading, saving).",
      "Sadece uzun karelerde 1785 MHz (yukleme, kayit)."},
     NULL, NULL},
    {"display", "saltynx", {"Status Monitor FPS", "Status Monitor FPS"},
     {"Report the frame rate to SaltyNX (Status Monitor's FPS counter).",
      "Kare hizini SaltyNX'e bildir (Status Monitor FPS sayaci)."},
     NULL, NULL},
    {"game", "keep_obb_files", {"Keep the OBB files", "OBB dosyalarini tut"},
     {"Off: each OBB is emptied after it is extracted (frees ~800 MB).",
      "Kapali: her OBB cikarildiktan sonra bosaltilir (~800 MB yer acar)."},
     NULL, NULL},
    {"launcher", "show_menu", {"This screen at start", "Baslangicta bu ekran"},
     {"Off: the game starts at once; hold L or R while it starts to come here.",
      "Kapali: oyun hemen acilir; buraya gelmek icin acilirken L ya da R basili tut."},
     NULL, NULL},
};
#define NITEMS ((int)(sizeof k_items / sizeof k_items[0]))
/* rows: 0 start, 1..NITEMS the options, NITEMS + 1 quit */
#define ROW_START 0
#define ROW_QUIT (NITEMS + 1)

static int lang_ui(void) {
  const char *l = rt_config_get("game", "language");
  return l && !strcmp(l, "tr") ? TR : EN;
}

/* The n-th '|' or ',' separated field of s into out. */
static void field(const char *s, int n, char *out, size_t cap, char sep) {
  out[0] = 0;
  for (int i = 0; s && i < n; i++) {
    s = strchr(s, sep);
    if (s)
      s++;
  }
  if (!s)
    return;
  const char *e = strchr(s, sep);
  size_t len = e ? (size_t)(e - s) : strlen(s);
  if (len >= cap)
    len = cap - 1;
  memcpy(out, s, len);
  out[len] = 0;
}

static int nfields(const char *s, char sep) {
  if (!s || !*s)
    return 0;
  int n = 1;
  for (; *s; s++)
    n += *s == sep;
  return n;
}

static int is_bool(const MenuItem *it) { return rt_config_choices(it->section, it->key) == NULL; }

static int choice_index(const MenuItem *it) {
  const char *ch = rt_config_choices(it->section, it->key), *v = rt_config_get(it->section, it->key);
  char f[32];
  for (int i = 0, n = nfields(ch, ','); i < n; i++) {
    field(ch, i, f, sizeof f, ',');
    if (!strcasecmp(f, v))
      return i;
  }
  return 0;
}

static void value_text(const MenuItem *it, int ui, char *out, size_t cap) {
  if (is_bool(it)) {
    snprintf(out, cap, "%s", k_onoff[ui][rt_config_bool(it->section, it->key) ? 1 : 0]);
    return;
  }
  const char *shown = ui == TR && it->values_tr ? it->values_tr : it->values;
  if (shown)
    field(shown, choice_index(it), out, cap, '|');
  else
    snprintf(out, cap, "%s", rt_config_get(it->section, it->key));
}

static int g_changed;

static void step(const MenuItem *it, int dir) {
  if (is_bool(it)) {
    rt_config_set(it->section, it->key, rt_config_bool(it->section, it->key) ? "false" : "true");
  } else {
    const char *ch = rt_config_choices(it->section, it->key);
    int n = nfields(ch, ',');
    if (n <= 0)
      return;
    int i = (choice_index(it) + dir + n) % n;
    char f[32];
    field(ch, i, f, sizeof f, ',');
    rt_config_set(it->section, it->key, f);
  }
  g_changed = 1;
}

/* ------------------------------------------------------------------ draw */
#define COLS 80

static void at(int row, int col) { printf("\x1b[%d;%dH", row, col); }

static void centred(int row, const char *s, const char *color) {
  int n = (int)strlen(s);
  at(row, n < COLS ? (COLS - n) / 2 + 1 : 1);
  printf("%s%s\x1b[0m", color, s);
}

static void draw(int sel) {
  int ui = lang_ui();
  printf("\x1b[2J");
  centred(3, PORT_TITLE, "\x1b[32;1m");
  centred(5, ui == TR ? "Ayarlar" : "Settings", "\x1b[37;1m");

  int row = 8;
  const char *start = ui == TR ? "Oyunu baslat" : "Start the game";
  at(row, 10);
  printf("%s  %s  \x1b[0m", sel == ROW_START ? "\x1b[30;42m" : "\x1b[32;1m", start);
  row += 2;
  for (int i = 0; i < NITEMS; i++, row++) {
    char v[64];
    value_text(&k_items[i], ui, v, sizeof v);
    int me = sel == i + 1;
    at(row, 10);
    printf("%s %-30s %-34s\x1b[0m", me ? "\x1b[30;47m" : "", k_items[i].label[ui], v);
  }
  row++;
  at(row, 10);
  printf("%s  %s  \x1b[0m", sel == ROW_QUIT ? "\x1b[30;41m" : "\x1b[31;1m", ui == TR ? "Cikis" : "Quit");

  /* the selected option's help */
  if (sel >= 1 && sel <= NITEMS) {
    const char *h = k_items[sel - 1].help[ui];
    centred(row + 3, h, "\x1b[33m");
  }
  centred(42,
          ui == TR ? "Yukari/Asagi: sec    Sol/Sag ya da A: degistir    +: baslat"
                   : "Up/Down: choose    Left/Right or A: change    +: start",
          "\x1b[36m");
  if (g_changed)
    centred(43, ui == TR ? "Degisiklikler oyun baslarken config.ini'ye yazilir."
                         : "Changes are written to config.ini when the game starts.",
            "\x1b[37m");
  fflush(stdout);
  consoleUpdate(NULL);
}

/* ------------------------------------------------------------------ run */
/* 1: the player chose to quit. */
int wb_menu_run(void) {
  if (!log_console_active())
    return 0;
  rt_pad_setup(1, 1);
  PadState pad;
  padInitializeDefault(&pad);
  padUpdate(&pad);
  svcSleepThread(30000000LL);
  padUpdate(&pad);
  u64 held0 = padGetButtons(&pad);
  int forced = (held0 & (HidNpadButton_L | HidNpadButton_R)) != 0;
  if (!rt_config_bool("launcher", "show_menu") && !forced)
    return 0;
  debugPrintf("[menu] settings screen%s\n", forced ? " (L/R held)" : "");

  int sel = ROW_START, quit = 0, dirty = 1;
  u64 repeat_at = 0;
  const u64 move = HidNpadButton_AnyUp | HidNpadButton_AnyDown;
  /* buttons held while the screen comes up do nothing until let go */
  u64 ignore = held0;
  for (;;) {
    if (rt_exit_requested() || !appletMainLoop()) {
      quit = 1;
      break;
    }
    rt_applet_poll();
    if (!rt_focused()) {
      svcSleepThread(50000000LL);
      dirty = 1;
      continue;
    }
    padUpdate(&pad);
    u64 held = padGetButtons(&pad);
    ignore &= held;
    u64 down = padGetButtonsDown(&pad) & ~ignore;
    u64 now = armTicksToNs(armGetSystemTick()) / 1000000ull;
    /* up / down repeat while held */
    if (held & move & ~ignore) {
      if (down & move)
        repeat_at = now + 400;
      else if (now >= repeat_at) {
        down |= held & move;
        repeat_at = now + 90;
      }
    }
    if (down & HidNpadButton_AnyUp) {
      sel = sel == 0 ? ROW_QUIT : sel - 1;
      dirty = 1;
    }
    if (down & HidNpadButton_AnyDown) {
      sel = sel == ROW_QUIT ? 0 : sel + 1;
      dirty = 1;
    }
    if (sel >= 1 && sel <= NITEMS) {
      if (down & (HidNpadButton_AnyRight | HidNpadButton_A)) {
        step(&k_items[sel - 1], 1);
        dirty = 1;
      } else if (down & HidNpadButton_AnyLeft) {
        step(&k_items[sel - 1], -1);
        dirty = 1;
      }
    }
    if ((down & HidNpadButton_Plus) || (sel == ROW_START && (down & HidNpadButton_A)))
      break;
    if (sel == ROW_QUIT && (down & HidNpadButton_A)) {
      quit = 1;
      break;
    }
    if (dirty) {
      draw(sel);
      dirty = 0;
    }
    svcSleepThread(16000000LL);
  }

  if (g_changed) {
    int r = rt_config_save();
    debugPrintf("[menu] config.ini %s\n", r == 0 ? "saved" : "NOT saved");
    wb_clock_reconfigure();
  }
  printf("\x1b[2J");
  fflush(stdout);
  consoleUpdate(NULL);
  debugPrintf("[menu] %s\n", quit ? "quit" : "start");
  return quit;
}
