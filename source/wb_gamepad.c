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
 * it opens its own. The extracted OBB is left as it is.
 */
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include <stdlib.h>
#include <miniz/miniz.h> /* the runtime's zlib */

#include "dcr_setup.h" /* rt_root_path */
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

/* The runtime's path rules' last word (dcr_path.c): the game's
 * .../Textures/gamepad_layout.dds -> ours. real may be out itself. */
const char *port_path_fixup(const char *real, char *out, size_t cap) {
  if (!g_gp_path[0] || !real)
    return real;
  size_t n = strlen(real), k = sizeof GP_NAME - 1;
  if (n < k || strcasecmp(real + n - k, GP_NAME))
    return real;
  static int told;
  if (!told++)
    debugPrintf("[gamepad] %s -> %s\n", real, g_gp_path);
  snprintf(out, cap, "%s", g_gp_path);
  return out;
}
