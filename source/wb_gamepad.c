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
 * <game folder>/launcher/gamepad_buttons.dds.
 *
 * The banner selection (a presentation of the module: prsnt_banner_selection)
 * has only a "Next page" button, out of the gamepad's reach. Its compiled
 * script gets L / R for the pages (key_clicked 102 / 103: the game's keys are
 * Android's) and the L / R pictures in its top corners (two meshes added to
 * meshes.txt for the atlas's g_buttons_lb / rb): the game is given patched
 * copies of presentations.txt and meshes.txt (launcher/), both or neither.
 *
 * The extracted OBB is left as it is in every case.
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

/* ------------------------------------------------- the banner selection */
static char g_pr_path[512], g_me_path[512];
static int g_pr_state; /* 0 not tried, 1 ours, -1 the game's own */

static char *slurp(const char *path, long *n) {
  long sz = rt_file_size(path);
  if (sz <= 0 || sz > 8 << 20)
    return NULL;
  FILE *f = fopen(path, "rb");
  char *b = f ? malloc(sz + 1) : NULL;
  if (b && fread(b, 1, sz, f) != (size_t)sz) {
    free(b);
    b = NULL;
  }
  if (f)
    fclose(f);
  if (b)
    b[sz] = 0, *n = sz;
  return b;
}

/* A growing text. */
typedef struct {
  char *p;
  size_t n, cap;
} Txt;
static void put(Txt *t, const char *s, size_t n) {
  if (!t->p && t->cap == (size_t)-1)
    return;
  if (t->n + n + 1 > t->cap) {
    size_t c = (t->n + n + 1) * 2;
    char *q = realloc(t->p, c);
    if (!q) {
      free(t->p);
      t->p = NULL, t->cap = (size_t)-1;
      return;
    }
    t->p = q, t->cap = c;
  }
  memcpy(t->p + t->n, s, n);
  t->n += n;
  t->p[t->n] = 0;
}
static void puts_(Txt *t, const char *s) { put(t, s, strlen(s)); }

/* A trigger's line ("<interval>  <count> <ops...> "), with more operations:
 * at the end, or (first) right after its first operation. */
static int more_ops_at(Txt *out, const char *line, size_t len, int added, const char *ops, int first);
static int more_ops(Txt *out, const char *line, size_t len, int added, const char *ops) {
  return more_ops_at(out, line, len, added, ops, 0);
}
static int more_ops_at(Txt *out, const char *line, size_t len, int added, const char *ops, int first) {
  char head[32];
  int count, used = 0;
  if (sscanf(line, "%31s %d%n", head, &count, &used) != 2 || (size_t)used > len)
    return -1;
  char num[48];
  snprintf(num, sizeof num, "%s  %d", head, count + added);
  puts_(out, num);
  size_t end = len;
  while (end > (size_t)used && (line[end - 1] == ' ' || line[end - 1] == '\r'))
    end--;
  if (first) {
    /* " <opcode> <n> <n args>": past the first operation */
    const char *q = line + used;
    unsigned long long op;
    int nargs, k = 0;
    if (sscanf(q, " %llu %d%n", &op, &nargs, &k) != 2 || nargs < 0 || nargs > 16)
      return -1;
    q += k;
    for (int a = 0; a < nargs; a++) {
      unsigned long long v;
      int n = 0;
      if (sscanf(q, " %llu%n", &v, &n) != 1)
        return -1;
      q += n;
    }
    if (q > line + end)
      return -1;
    put(out, line + used, q - (line + used));
    puts_(out, " ");
    puts_(out, ops);
    put(out, q + 1, end > (size_t)(q + 1 - line) ? end - (q + 1 - line) : 0);
    puts_(out, " ");
    return 0;
  }
  put(out, line + used, end - used);
  puts_(out, ops);
  puts_(out, " ");
  return 0;
}

#define TAG(t, v) (((unsigned long long)(t) << 56) | (unsigned long long)(v))
#define REG0 TAG(1, 0)

static int write_text(const char *path, const char *b, size_t n) {
  FILE *f = fopen(path, "wb");
  size_t put_ = f ? fwrite(b, 1, n, f) : 0;
  if (f)
    fclose(f);
  if (put_ != n) {
    remove(path);
    return -1;
  }
  return 0;
}

/* dir: the module's folder (with its meshes.txt and presentations.txt). */
static int patch_banner_selection(const char *dir) {
  char mpath[512], ppath[512];
  snprintf(mpath, sizeof mpath, "%s/meshes.txt", dir);
  snprintf(ppath, sizeof ppath, "%s/presentations.txt", dir);
  long mn = 0, pn = 0;
  char *m = slurp(mpath, &mn), *p = slurp(ppath, &pn);
  Txt mo = {0}, po = {0};
  int ok = 0;
  const char *why = "files not read";
  if (!m || !p)
    goto out;
  /* meshes.txt: "<count>\n" then a line each; two more at the end */
  int nmesh = atoi(m);
  char *mrest = strchr(m, '\n');
  why = "meshes.txt not as expected";
  if (nmesh <= 0 || nmesh > 100000 || !mrest || strstr(m, "\nmesh_g_buttons_lb "))
    goto out;
  char num[32];
  snprintf(num, sizeof num, "%d", nmesh + 2);
  puts_(&mo, num);
  puts_(&mo, mrest);
  if (mo.n && mo.p[mo.n - 1] != '\n')
    puts_(&mo, "\n");
  puts_(&mo, "mesh_g_buttons_lb 0 g_buttons_lb 0.000000 0.000000 0.000000 0.000000 0.000000 0.000000 1.000000 1.000000 "
             "1.000000\n"
             "mesh_g_buttons_rb 0 g_buttons_rb 0.000000 0.000000 0.000000 0.000000 0.000000 0.000000 1.000000 1.000000 "
             "1.000000\n");
  /* presentations.txt: prsnt_banner_selection and its three triggers */
  why = "prsnt_banner_selection not as expected";
  char *h = strstr(p, "\nprsnt_banner_selection 0 53 3");
  if (!h)
    goto out;
  char *l1 = strchr(h + 1, '\n');
  char *l2 = l1 ? strchr(l1 + 1, '\n') : NULL;
  char *l3 = l2 ? strchr(l2 + 1, '\n') : NULL;
  char *l4 = l3 ? strchr(l3 + 1, '\n') : NULL;
  if (!l4)
    goto out;
  l1++, l2++, l3++, l4++;
  /* the event trigger's next page: val_add $page 1, val_mod $page 8, start_presentation <this> */
  unsigned long long page = 0, page2 = 0, prsnt = 0;
  const char *q = l2;
  int found = 0;
  while ((q = strstr(q, " 2105 2 ")) && q < l3 && !found) {
    if (sscanf(q, " 2105 2 %llu 1 2109 2 %llu 8 900 1 %llu ", &page, &page2, &prsnt) == 3 && page == page2 &&
        (prsnt >> 56) == 21)
      found = 1;
    q++;
  }
  if (!found)
    goto out;
  /* ti_on_presentation_run: R next page, L the one before */
  char run[512];
  snprintf(run, sizeof run,
           " 4 0 71 1 103 2105 2 %llu 1 2109 2 %llu 8 900 1 %llu 3 0"
           " 4 0 71 1 102 2105 2 %llu 7 2109 2 %llu 8 900 1 %llu 3 0",
           page, page, prsnt, page, page, prsnt);
  /* ti_on_presentation_load: the pictures, top corners. g_buttons_lb / rb
   * are 0.367 x 0.239 from their bottom left corner, up and right; at size
   * 160 (1000 = the screen's width) that is 59 x 38. They are made first,
   * before the presentation's own overlays: made last, they were taken into
   * the gamepad's walk over the banners and broke it. */
  char load[512];
  unsigned long long lb = TAG(20, nmesh), rb = TAG(20, nmesh + 1);
  snprintf(load, sizeof load,
           "911 2 %llu %llu 729 2 1 15 730 2 1 697 926 2 %llu 1 729 2 1 160 730 2 1 160 925 2 %llu 1"
           " 911 2 %llu %llu 729 2 1 926 730 2 1 697 926 2 %llu 1 729 2 1 160 730 2 1 160 925 2 %llu 1 ",
           REG0, lb, REG0, REG0, REG0, rb, REG0, REG0);
  put(&po, p, l1 - p);
  if (more_ops_at(&po, l1, l2 - 1 - l1, 14, load, 1))
    goto out;
  puts_(&po, "\n");
  put(&po, l2, l3 - l2);
  if (more_ops(&po, l3, l4 - 1 - l3, 12, run))
    goto out;
  puts_(&po, "\n");
  puts_(&po, l4);
  why = "out of memory";
  if (!mo.p || !po.p)
    goto out;
  char dirl[512];
  rt_root_path(dirl, sizeof dirl, "launcher");
  mkdir(dirl, 0777);
  rt_root_path(g_me_path, sizeof g_me_path, "launcher/meshes.txt");
  rt_root_path(g_pr_path, sizeof g_pr_path, "launcher/presentations.txt");
  why = "not written";
  if ((!same(g_me_path, (unsigned char *)mo.p, mo.n) && write_text(g_me_path, mo.p, mo.n)) ||
      (!same(g_pr_path, (unsigned char *)po.p, po.n) && write_text(g_pr_path, po.p, po.n)))
    goto out;
  ok = 1;
out:
  debugPrintf("[gamepad] the banner selection (%s): %s\n", dir,
              ok ? "L / R change the page, their pictures in the corners" : why);
  free(m);
  free(p);
  free(mo.p);
  free(po.p);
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
  int me = ends_with(real, "/meshes.txt"), pr = !me && ends_with(real, "/presentations.txt");
  if ((me || pr) && (g_pr_state == 1 || rt_file_size(real) > 0)) {
    static Mutex lock;
    mutexLock(&lock);
    if (!g_pr_state) {
      char dir[512];
      snprintf(dir, sizeof dir, "%s", real); /* real may be out */
      char *slash = strrchr(dir, '/');
      if (slash)
        *slash = 0;
      g_pr_state = slash ? patch_banner_selection(dir) : -1;
    }
    int st = g_pr_state;
    mutexUnlock(&lock);
    if (st == 1) {
      snprintf(out, cap, "%s", me ? g_me_path : g_pr_path);
      return out;
    }
    return real;
  }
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
