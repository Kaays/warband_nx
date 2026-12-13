/* wb_keys.c -- the battle buttons, moved where they are harder to hit by
 * accident.
 *
 * The game's own gamepad layout (Game_keys::load_controls, used when there
 * is no controls.dat): A (KEYCODE_BUTTON_A, 96) jumps, B (97) drops the
 * weapon, Y (100) uses / talks, X (99) kicks. B sits under the thumb in
 * battle, and one touch throws the weapon away. The port's layout:
 *   A drops the weapon, B jumps, X uses, Y kicks.
 * Each action is an 8-byte row of game_keys (an exported global; keyboard
 * key, then gamepad keycode). The four move only when all four still hold
 * the game's defaults: buttons the player rebound in the controls menu
 * (saved in controls.dat) stay where they put them. Applied once the game
 * has loaded its controls (initialize_stuff, before the main menu reads the
 * licence). [controls] button_layout = game keeps the game's layout, and
 * puts it back when the port's was saved to controls.dat. MIT. */
#include <stdint.h>

#include "util.h"
#include "wb.h"

enum { KC_A = 96, KC_B = 97, KC_X = 99, KC_Y = 100 };

typedef struct {
  const char *what;
  unsigned off; /* the gamepad keycode's word in game_keys */
  int game, port;
} KeyMove;

static const KeyMove k_moves[] = {
    {"drop weapon", 0x84, KC_B, KC_A},
    {"jump", 0x2c, KC_A, KC_B},
    {"use", 0x24, KC_Y, KC_X},
    {"kick", 0x44, KC_X, KC_Y},
};

void wb_keys_apply(void) {
  static int done;
  if (done)
    return;
  done = 1;
  volatile int32_t *keys = (volatile int32_t *)so_try_find_addr_rx(&g_wb_mod, "game_keys");
  if (!keys) {
    debugPrintf("[keys] no game_keys: the game's button layout\n");
    return;
  }
  /* All four or none: moving only some could put two actions on one
   * button. */
  int on_default = 0, on_port = 0;
  for (unsigned i = 0; i < sizeof k_moves / sizeof k_moves[0]; i++) {
    int32_t v = keys[k_moves[i].off / 4];
    on_default += v == k_moves[i].game;
    on_port += v == k_moves[i].port;
  }
  if (g_wb_cfg.button_layout != 0) {
    if (on_port == 4) /* the port's layout, saved by the controls menu */
      for (unsigned i = 0; i < sizeof k_moves / sizeof k_moves[0]; i++)
        keys[k_moves[i].off / 4] = k_moves[i].game;
    debugPrintf("[keys] the game's button layout (config.ini)\n");
    return;
  }
  if (on_port == 4) {
    debugPrintf("[keys] battle buttons already A drop, B jump, X use, Y kick\n");
    return;
  }
  if (on_default != 4) {
    debugPrintf("[keys] battle buttons rebound in the game (%d of 4 on the defaults): left as they are\n",
                on_default);
    return;
  }
  for (unsigned i = 0; i < sizeof k_moves / sizeof k_moves[0]; i++)
    keys[k_moves[i].off / 4] = k_moves[i].port;
  debugPrintf("[keys] battle buttons: A drop weapon, B jump, X use, Y kick\n");
}

/* ------------------------------------------------- the map's time, faster
 * The PC version runs the world map's time faster with Ctrl+Space; this one
 * has nothing like it. Map_window::check (each frame on the map) hands the
 * frame's time to Game::tick, which moves the parties, the clock, the
 * triggers. That one call goes through wb_map_tick: with ZL + ZR held
 * (wb_input.c) it is handed map_fast_forward times the time. The camera,
 * the menus and the rest of the frame keep the real time. */
#define MAP_TICK_CALL 0x322d94u /* in Map_window::check: bl Game::tick */
#define GAME_TICK 0x32ac88u     /* Game::tick(float) */
#define MAP_STUB_AT 0x25473cu   /* get_unicode_char (never called), after the frame limiter's stub */

typedef void (*game_tick_fn)(void *game, float dt);
static game_tick_fn g_game_tick;

static void wb_map_tick(void *game, float dt) {
  static int was;
  int fast = g_wb_map_fast && g_wb_cfg.map_fast > 1;
  if (fast != was) {
    was = fast;
    debugPrintf("[keys] map time %s\n", fast ? "faster (ZL + ZR)" : "normal");
  }
  g_game_tick(game, fast ? dt * (float)g_wb_cfg.map_fast : dt);
}

static uint32_t branch(uint32_t from, uint32_t to, int link) {
  return (link ? 0xEB000000u : 0xEA000000u) | (((to - (from + 8)) >> 2) & 0x00FFFFFFu);
}

void wb_keys_patch_map_tick(void) {
  if (g_wb_cfg.map_fast <= 1)
    return;
  uintptr_t base = (uintptr_t)g_wb_mod.load_virtbase;
  uint32_t *call = (uint32_t *)(base + MAP_TICK_CALL), *stub = (uint32_t *)(base + MAP_STUB_AT);
  if (*call != branch(MAP_TICK_CALL, GAME_TICK, 1) || *stub != 0xE59F1094u) {
    debugPrintf("[keys] map fast-forward: code not as expected (0x%08x 0x%08x); off\n", (unsigned)*call,
                (unsigned)*stub);
    return;
  }
  g_game_tick = (game_tick_fn)(base + GAME_TICK);
  /* r0 = the game, r1 = dt (softfp); lr is the call's return: a tail call */
  uint32_t code[3] = {
      0xE59FC000u, /* ldr r12, [pc, #0] */
      0xE12FFF1Cu, /* bx  r12 (wb_map_tick) */
      (uint32_t)(uintptr_t)wb_map_tick,
  };
  uint32_t bl = branch(MAP_TICK_CALL, MAP_STUB_AT, 1);
  if (so_patch_code(stub, code, sizeof code) || so_patch_code(call, &bl, sizeof bl)) {
    debugPrintf("[keys] map fast-forward: patch failed; off\n");
    return;
  }
  debugPrintf("[keys] map fast-forward: ZL + ZR, x%d\n", g_wb_cfg.map_fast);
}
