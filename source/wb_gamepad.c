/* wb_gamepad.c -- the Options > Controls picture for a Switch Lite. MIT.
 *
 * The game shows Textures/gamepad_layout.dds there: the NVIDIA Shield
 * controller, with what each button does. The port has its own drawing
 * (tools/make_gamepad_layout.py: a Switch Lite, the same labels on the
 * Switch's buttons), built into the program in every language of the port
 * and two versions of each -- the port's battle layout (A drop, B jump, X use,
 * Y kick) and the game's (wb_gamepad_art.S: zlib-compressed). At start the
 * one for the game's language and [controls] button_layout is written to
 * <game folder>/launcher/gamepad_layout.dds (once; again when the layout or
 * the picture changes), and port_path_fixup() gives the game that file when
 * it opens its own.
 *
 * The button pictures in screens' corners (Textures/gamepad_buttons.dds, an
 * atlas: LB / RB to change tabs...) get the Switch's names: when the game
 * first opens the atlas, the player's own is read, six of its cells are
 * replaced by ours (L, R, ZL, ZR, +, -; DXT5 blocks from
 * tools/make_gamepad_layout.py) and the game is given that copy,
 * <game folder>/launcher/gamepad_buttons.dds. The extracted OBB is left as it
 * is in both cases.
 */
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include <stdlib.h>

#include <switch.h>

#include "dcr_setup.h" /* rt_root_path; miniz, the runtime's zlib */
#include "util.h"
#include "wb.h"

/* wb_gamepad_art.S (tools/make_gamepad_layout.py): "<lang>_<layout>" */
typedef struct {
  const char *name;
  const unsigned char *data;
  uint32_t size, unpacked;
} GpArt;
extern const GpArt wb_gp_art[];

static const GpArt *find(const char *lang, const char *layout) {
  char want[32];
  snprintf(want, sizeof want, "%s_%s", lang, layout);
  for (const GpArt *a = wb_gp_art; a->name; a++)
    if (!strcmp(a->name, want))
      return a;
  return NULL;
}

#define GP_FILE "launcher/gamepad_layout.dds"
#define GP_NAME "/gamepad_layout.dds"
#define GB_FILE "launcher/gamepad_buttons.dds"
#define GB_NAME "/gamepad_buttons.dds"
#define GB_SIZE (128 + 512 * 512) /* the atlas: 512 x 512 DXT5, no mipmaps */

static char g_gp_path[512]; /* "": the game's own picture */

/* The file already there is this picture? */
static int same(const char *path, const unsigned char *b, size_t n) {
  if (rt_file_size(path) != (long)n)
    return 0;
  FILE *f = fopen(path, "rb");
  if (!f)
    return 0;
  static unsigned char buf[64 * 1024];
  size_t off = 0, got;
  int eq = 1;
  while (eq && (got = fread(buf, 1, sizeof buf, f)) > 0) {
    eq = off + got <= n && !memcmp(buf, b + off, got);
    off += got;
  }
  fclose(f);
  return eq && off == n;
}

void wb_gamepad_prepare(void) {
  const char *layout = g_wb_cfg.button_layout == 1 ? "game" : "port";
  const char *lang = g_wb_cfg.lang && *g_wb_cfg.lang ? g_wb_cfg.lang : "en";
  if (!strcmp(lang, "engb"))
    lang = "en";
  const GpArt *a = find(lang, layout);
  if (!a)
    a = find("en", layout);
  if (!a)
    return;
  unsigned char *b = malloc(a->unpacked);
  mz_ulong n = a->unpacked;
  if (!b || mz_uncompress(b, &n, a->data, a->size) != MZ_OK || n != a->unpacked) {
    debugPrintf("[gamepad] %s: not unpacked; the Controls tab keeps the Shield's picture\n", a->name);
    free(b);
    return;
  }
  char path[512];
  rt_root_path(path, sizeof path, GP_FILE);
  if (!same(path, b, n)) {
    char dir[512];
    rt_root_path(dir, sizeof dir, "launcher");
    mkdir(dir, 0777); /* there already, or made */
    FILE *f = fopen(path, "wb");
    size_t put = f ? fwrite(b, 1, n, f) : 0;
    if (f)
      fclose(f);
    if (put != n) {
      debugPrintf("[gamepad] %s: not written; the Controls tab keeps the Shield's picture\n", path);
      remove(path);
      free(b);
      return;
    }
  }
  free(b);
  snprintf(g_gp_path, sizeof g_gp_path, "%s", path);
  debugPrintf("[gamepad] the Controls tab shows the Switch Lite (%s)\n", a->name);
}

/* ---------------------------------------------------------- the buttons */
static char g_gb_path[512];
static int g_gb_state; /* 0 not tried, 1 ours, -1 the game's own */
static Mutex g_gb_lock;

static uint32_t rd32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static unsigned rd16(const unsigned char *p) { return p[0] | p[1] << 8; }

/* The player's atlas (orig) with our cells over it, written for the game. */
static int patch_buttons(const char *orig) {
  const GpArt *a = NULL;
  for (const GpArt *x = wb_gp_art; x->name; x++)
    if (!strcmp(x->name, "buttons"))
      a = x;
  if (!a)
    return -1;
  unsigned char *dds = malloc(GB_SIZE), *p = malloc(a->unpacked);
  int ok = 0;
  FILE *f = NULL;
  mz_ulong pn = a->unpacked;
  if (!dds || !p || mz_uncompress(p, &pn, a->data, a->size) != MZ_OK || pn < 8 || memcmp(p, "WBGP", 4))
    goto out;
  long have = rt_file_size(orig);
  if (have != GB_SIZE || !(f = fopen(orig, "rb")) || fread(dds, 1, GB_SIZE, f) != GB_SIZE) {
    debugPrintf("[gamepad] %s: %ld bytes, not the %d of the atlas this knows; left as it is\n", orig, have, GB_SIZE);
    goto out;
  }
  fclose(f);
  f = NULL;
  /* the atlas this was made for: "DDS ", 512 x 512, DXT5 */
  if (memcmp(dds, "DDS ", 4) || rd32(dds + 12) != 512 || rd32(dds + 16) != 512 || memcmp(dds + 84, "DXT5", 4)) {
    debugPrintf("[gamepad] %s: not the 512 x 512 DXT5 atlas this knows; left as it is\n", orig);
    goto out;
  }
  const unsigned char *q = p + 8, *end = p + pn;
  for (uint32_t c = rd32(p + 4); c--;) {
    if (q + 8 > end)
      goto out;
    unsigned x = rd16(q), y = rd16(q + 2), w = rd16(q + 4), h = rd16(q + 6), bw = w / 4;
    q += 8;
    if (x % 4 || y % 4 || w % 4 || h % 4 || x + w > 512 || y + h > 512 || q + bw * (h / 4) * 16 > end)
      goto out;
    for (unsigned r = 0; r < h / 4; r++, q += bw * 16)
      memcpy(dds + 128 + ((y / 4 + r) * 128 + x / 4) * 16, q, bw * 16);
  }
  rt_root_path(g_gb_path, sizeof g_gb_path, GB_FILE);
  char dir[512];
  rt_root_path(dir, sizeof dir, "launcher");
  mkdir(dir, 0777);
  if (!same(g_gb_path, dds, GB_SIZE)) {
    if (!(f = fopen(g_gb_path, "wb")) || fwrite(dds, 1, GB_SIZE, f) != GB_SIZE) {
      if (f)
        fclose(f);
      f = NULL;
      remove(g_gb_path);
      goto out;
    }
    fclose(f);
    f = NULL;
  }
  ok = 1;
out:
  if (f)
    fclose(f);
  free(dds);
  free(p);
  debugPrintf("[gamepad] the button pictures (%s): %s\n", orig,
              ok ? "the Switch's names (L, R, ZL, ZR, +, -)" : "the game's own");
  return ok ? 1 : -1;
}

static int ends_with(const char *s, const char *tail) {
  size_t n = strlen(s), k = strlen(tail);
  return n >= k && !strcasecmp(s + n - k, tail);
}

/* The runtime's path rules' last word (dcr_path.c): the game's
 * .../Textures/gamepad_layout.dds and gamepad_buttons.dds -> ours. real may
 * be out itself. */
const char *port_path_fixup(const char *real, char *out, size_t cap) {
  if (!real)
    return real;
  if (g_gp_path[0] && ends_with(real, GP_NAME)) {
    static int told;
    if (!told++)
      debugPrintf("[gamepad] %s -> %s\n", real, g_gp_path);
    snprintf(out, cap, "%s", g_gp_path);
    return out;
  }
  /* The game looks for its textures in more than one folder (the patch's,
   * the module's, the main one): where there is no file, it is not ours to
   * decide yet. */
  if (ends_with(real, GB_NAME) && (g_gb_state == 1 || rt_file_size(real) > 0)) {
    mutexLock(&g_gb_lock);
    if (!g_gb_state) {
      char orig[512];
      snprintf(orig, sizeof orig, "%s", real); /* real may be out */
      g_gb_state = patch_buttons(orig);
    }
    int st = g_gb_state;
    mutexUnlock(&g_gb_lock);
    if (st == 1) {
      snprintf(out, cap, "%s", g_gb_path);
      return out;
    }
  }
  return real;
}
