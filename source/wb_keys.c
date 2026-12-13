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
