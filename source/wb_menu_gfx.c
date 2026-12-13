/* wb_menu_gfx.c -- the settings screen's picture (wb_menu_gfx.h).
 *
 * Software drawing into an RGBA canvas: the background cover-scaled
 * (bilinear), a parchment panel in a stone frame at the left (the main
 * menu's), the logo on it, then each frame the rows in EB Garamond
 * (stb_truetype, the font embedded: wb_menu_font.c). The console's
 * framebuffer is RGB565: mg_to_565 dithers into it (4x4 Bayer). MIT. */
#include "wb_menu_gfx.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb_truetype.h"

extern const unsigned char wb_menu_font[];
extern const size_t wb_menu_font_size;

/* layout: the panel */
#define PX0 40
#define PY0 34
#define PX1 690
#define PY1 686
#define FRAME 9  /* the stone frame */
#define INX0 (PX0 + FRAME + 14)
#define INX1 (PX1 - FRAME - 14)

static uint32_t *g_base, *g_canvas;
static stbtt_fontinfo g_font;
static int g_font_ok;

static uint32_t rgba(int r, int g, int b, int a) {
  return (uint32_t)(r & 255) | ((uint32_t)(g & 255) << 8) | ((uint32_t)(b & 255) << 16) | ((uint32_t)(a & 255) << 24);
}
#define R_(c) ((int)((c)&255))
#define G_(c) ((int)(((c) >> 8) & 255))
#define B_(c) ((int)(((c) >> 16) & 255))
#define A_(c) ((int)(((c) >> 24) & 255))

static inline void blend(uint32_t *d, uint32_t c, int a) { /* a 0..255 */
  if (a <= 0)
    return;
  if (a >= 255) {
    *d = c | 0xFF000000u;
    return;
  }
  uint32_t o = *d;
  int r = R_(o) + ((R_(c) - R_(o)) * a) / 255;
  int g = G_(o) + ((G_(c) - G_(o)) * a) / 255;
  int b = B_(o) + ((B_(c) - B_(o)) * a) / 255;
  *d = rgba(r, g, b, 255);
}

static void fill(uint32_t *cv, int x0, int y0, int x1, int y1, uint32_t c, int a) {
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > MG_W) x1 = MG_W;
  if (y1 > MG_H) y1 = MG_H;
  for (int y = y0; y < y1; y++)
    for (int x = x0; x < x1; x++)
      blend(&cv[y * MG_W + x], c, a);
}

/* ------------------------------------------------------------------ DDS */
static void put565(uint32_t c, int *r, int *g, int *b) {
  *r = ((c >> 11) & 31) * 255 / 31;
  *g = ((c >> 5) & 63) * 255 / 63;
  *b = (c & 31) * 255 / 31;
}

/* the colour half of a BC1/2/3 block into 16 pixels (alpha 255 / BC1's 0) */
static void bc_color(const uint8_t *blk, uint32_t out[16], int bc1) {
  uint32_t c0 = blk[0] | (blk[1] << 8), c1 = blk[2] | (blk[3] << 8);
  int r[4], g[4], b[4], a[4] = {255, 255, 255, 255};
  put565(c0, &r[0], &g[0], &b[0]);
  put565(c1, &r[1], &g[1], &b[1]);
  if (c0 > c1 || !bc1) {
    r[2] = (2 * r[0] + r[1]) / 3, g[2] = (2 * g[0] + g[1]) / 3, b[2] = (2 * b[0] + b[1]) / 3;
    r[3] = (r[0] + 2 * r[1]) / 3, g[3] = (g[0] + 2 * g[1]) / 3, b[3] = (b[0] + 2 * b[1]) / 3;
  } else {
    r[2] = (r[0] + r[1]) / 2, g[2] = (g[0] + g[1]) / 2, b[2] = (b[0] + b[1]) / 2;
    r[3] = g[3] = b[3] = 0, a[3] = 0;
  }
  uint32_t bits = blk[4] | (blk[5] << 8) | (blk[6] << 16) | ((uint32_t)blk[7] << 24);
  for (int i = 0; i < 16; i++) {
    int k = (bits >> (2 * i)) & 3;
    out[i] = rgba(r[k], g[k], b[k], a[k]);
  }
}

static int mask_shift(uint32_t m) {
  int s = 0;
  if (!m)
    return 0;
  while (!(m & 1))
    m >>= 1, s++;
  return s;
}

int mg_load_dds(const char *path, MgImage *out, char *what, int cap) {
  memset(out, 0, sizeof *out);
  FILE *f = fopen(path, "rb");
  if (!f) {
    snprintf(what, cap, "cannot open");
    return -1;
  }
  uint8_t h[128];
  if (fread(h, 1, 128, f) != 128 || memcmp(h, "DDS ", 4)) {
    fclose(f);
    snprintf(what, cap, "not a DDS file");
    return -1;
  }
#define U32(o) ((uint32_t)h[o] | ((uint32_t)h[(o) + 1] << 8) | ((uint32_t)h[(o) + 2] << 16) | ((uint32_t)h[(o) + 3] << 24))
  int H = (int)U32(12), W = (int)U32(16);
  uint32_t pf_flags = U32(80), fourcc = U32(84), bits = U32(88);
  uint32_t mr = U32(92), mgk = U32(96), mb = U32(100), ma = U32(104);
#undef U32
  if (W <= 0 || H <= 0 || W > 8192 || H > 8192) {
    fclose(f);
    snprintf(what, cap, "size %dx%d", W, H);
    return -1;
  }
  int fmt = 0; /* 1 DXT1, 3 DXT3, 5 DXT5, 32/24 raw */
  if (pf_flags & 4) {
    if (fourcc == 0x31545844u) fmt = 1;      /* DXT1 */
    else if (fourcc == 0x33545844u) fmt = 3; /* DXT3 */
    else if (fourcc == 0x35545844u) fmt = 5; /* DXT5 */
  } else if (pf_flags & 0x40) {
    if (bits == 32 || bits == 24)
      fmt = (int)bits;
  }
  if (!fmt) {
    fclose(f);
    snprintf(what, cap, "%dx%d, format not handled (fourcc 0x%08x, %u bits)", W, H, (unsigned)fourcc,
             (unsigned)bits);
    return -1;
  }
  size_t size = fmt == 1 ? (size_t)((W + 3) / 4) * ((H + 3) / 4) * 8
              : fmt <= 5 ? (size_t)((W + 3) / 4) * ((H + 3) / 4) * 16
                         : (size_t)W * H * (fmt / 8);
  uint8_t *data = malloc(size);
  uint32_t *px = malloc((size_t)W * H * 4);
  if (!data || !px || fread(data, 1, size, f) != size) {
    fclose(f);
    free(data);
    free(px);
    snprintf(what, cap, "%dx%d, short file", W, H);
    return -1;
  }
  fclose(f);
  if (fmt <= 5) {
    int bw = (W + 3) / 4, bh = (H + 3) / 4, bsz = fmt == 1 ? 8 : 16;
    for (int by = 0; by < bh; by++)
      for (int bx = 0; bx < bw; bx++) {
        const uint8_t *blk = data + ((size_t)by * bw + bx) * bsz;
        uint32_t c[16];
        bc_color(fmt == 1 ? blk : blk + 8, c, fmt == 1);
        if (fmt == 3) {
          for (int i = 0; i < 16; i++) {
            int a = (blk[i / 2] >> ((i & 1) * 4)) & 15;
            c[i] = (c[i] & 0xFFFFFFu) | ((uint32_t)(a * 17) << 24);
          }
        } else if (fmt == 5) {
          int a0 = blk[0], a1 = blk[1], av[8];
          av[0] = a0, av[1] = a1;
          if (a0 > a1)
            for (int i = 1; i < 7; i++)
              av[i + 1] = ((7 - i) * a0 + i * a1) / 7;
          else {
            for (int i = 1; i < 5; i++)
              av[i + 1] = ((5 - i) * a0 + i * a1) / 5;
            av[6] = 0, av[7] = 255;
          }
          uint64_t abits = 0;
          for (int i = 0; i < 6; i++)
            abits |= (uint64_t)blk[2 + i] << (8 * i);
          for (int i = 0; i < 16; i++)
            c[i] = (c[i] & 0xFFFFFFu) | ((uint32_t)av[(abits >> (3 * i)) & 7] << 24);
        }
        for (int i = 0; i < 16; i++) {
          int x = bx * 4 + (i & 3), y = by * 4 + (i >> 2);
          if (x < W && y < H)
            px[(size_t)y * W + x] = c[i];
        }
      }
  } else {
    int bpp = fmt / 8;
    int sr = mask_shift(mr), sg = mask_shift(mgk), sb = mask_shift(mb), sa = mask_shift(ma);
    for (size_t i = 0; i < (size_t)W * H; i++) {
      const uint8_t *p = data + i * bpp;
      uint32_t v = p[0] | (p[1] << 8) | (p[2] << 16) | (bpp == 4 ? (uint32_t)p[3] << 24 : 0);
      int r = mr ? (int)((v & mr) >> sr) : 0, g = mgk ? (int)((v & mgk) >> sg) : 0;
      int b = mb ? (int)((v & mb) >> sb) : 0, a = ma && (pf_flags & 1) ? (int)((v & ma) >> sa) : 255;
      px[i] = rgba(r, g, b, a);
    }
  }
  free(data);
  out->px = px;
  out->w = W;
  out->h = H;
  snprintf(what, cap, "%dx%d %s", W, H, fmt == 1 ? "DXT1" : fmt == 3 ? "DXT3" : fmt == 5 ? "DXT5" : "RGBA");
  return 0;
}

void mg_free(MgImage *img) {
  free(img->px);
  img->px = NULL;
}

static uint32_t sample(const MgImage *s, float u, float v) { /* bilinear, u/v in pixels */
  if (u < 0) u = 0;
  if (v < 0) v = 0;
  if (u > s->w - 1) u = (float)(s->w - 1);
  if (v > s->h - 1) v = (float)(s->h - 1);
  int x0 = (int)u, y0 = (int)v, x1 = x0 + 1 < s->w ? x0 + 1 : x0, y1 = y0 + 1 < s->h ? y0 + 1 : y0;
  float fx = u - x0, fy = v - y0;
  uint32_t a = s->px[y0 * s->w + x0], b = s->px[y0 * s->w + x1], c = s->px[y1 * s->w + x0],
           d = s->px[y1 * s->w + x1];
#define L(ch) (int)((ch(a) * (1 - fx) + ch(b) * fx) * (1 - fy) + (ch(c) * (1 - fx) + ch(d) * fx) * fy + 0.5f)
  return rgba(L(R_), L(G_), L(B_), L(A_));
#undef L
}

/* ----------------------------------------------------------------- text */
static int text_width(const char *s, float px);

static unsigned next_cp(const char **ps) {
  const unsigned char *p = (const unsigned char *)*ps;
  unsigned cp = *p++;
  if (cp >= 0xC0) {
    int more = cp >= 0xF0 ? 3 : cp >= 0xE0 ? 2 : 1;
    cp &= 0x3Fu >> more;
    while (more-- && (*p & 0xC0) == 0x80)
      cp = (cp << 6) | (*p++ & 0x3Fu);
  }
  *ps = (const char *)p;
  return cp;
}

static int text_width(const char *s, float px) {
  if (!g_font_ok)
    return 0;
  float sc = stbtt_ScaleForPixelHeight(&g_font, px), w = 0;
  unsigned prev = 0;
  while (*s) {
    unsigned cp = next_cp(&s);
    int adv, lsb;
    stbtt_GetCodepointHMetrics(&g_font, (int)cp, &adv, &lsb);
    if (prev)
      w += sc * stbtt_GetCodepointKernAdvance(&g_font, (int)prev, (int)cp);
    w += sc * adv;
    prev = cp;
  }
  return (int)(w + 0.5f);
}

/* align: 0 left at x, 1 centred on x, 2 right edge at x; y is the baseline.
 * shadow: first the same in black, 2 px down and right. */
static void text_raw(uint32_t *cv, int x, int y, float px, uint32_t color, int alpha, int align, const char *s) {
  if (align)
    x -= align == 1 ? text_width(s, px) / 2 : text_width(s, px);
  float sc = stbtt_ScaleForPixelHeight(&g_font, px), pen = (float)x;
  unsigned prev = 0;
  static unsigned char bm[96 * 96];
  while (*s) {
    unsigned cp = next_cp(&s);
    if (prev)
      pen += sc * stbtt_GetCodepointKernAdvance(&g_font, (int)prev, (int)cp);
    int adv, lsb, x0, y0, x1, y1;
    stbtt_GetCodepointHMetrics(&g_font, (int)cp, &adv, &lsb);
    float fx = pen - floorf(pen);
    stbtt_GetCodepointBitmapBoxSubpixel(&g_font, (int)cp, sc, sc, fx, 0, &x0, &y0, &x1, &y1);
    int gw = x1 - x0, gh = y1 - y0;
    if (gw > 0 && gh > 0 && gw <= 96 && gh <= 96) {
      stbtt_MakeCodepointBitmapSubpixel(&g_font, bm, gw, gh, gw, sc, sc, fx, 0, (int)cp);
      int ox = (int)floorf(pen) + x0, oy = y + y0;
      for (int j = 0; j < gh; j++) {
        int yy = oy + j;
        if (yy < 0 || yy >= MG_H)
          continue;
        for (int i = 0; i < gw; i++) {
          int xx = ox + i;
          if (xx < 0 || xx >= MG_W || !bm[j * gw + i])
            continue;
          blend(&cv[yy * MG_W + xx], color, bm[j * gw + i] * alpha / 255);
        }
      }
    }
    pen += sc * adv;
    prev = cp;
  }
}

static void text(uint32_t *cv, int x, int y, float px, uint32_t color, int align, const char *s, int shadow) {
  if (!g_font_ok || !s)
    return;
  if (shadow)
    text_raw(cv, x + 2, y + 2, px, rgba(0, 0, 0, 255), 170, align, s);
  text_raw(cv, x, y, px, color, 255, align, s);
}

/* up to two lines of s, centred on x, within width */
static void text_wrapped(uint32_t *cv, int x, int y, int width, float px, uint32_t color, const char *s) {
  char line[2][256];
  int n = 0;
  line[0][0] = line[1][0] = 0;
  const char *p = s;
  while (*p && n < 2) {
    char try_[256];
    snprintf(try_, sizeof try_, "%s%s", line[n], line[n][0] ? " " : "");
    size_t tl = strlen(try_);
    const char *e = strchr(p, ' ');
    size_t wl = e ? (size_t)(e - p) : strlen(p);
    if (tl + wl >= sizeof try_)
      break;
    memcpy(try_ + tl, p, wl);
    try_[tl + wl] = 0;
    if (line[n][0] && text_width(try_, px) > width) {
      n++;
      continue;
    }
    snprintf(line[n], sizeof line[n], "%s", try_);
    p += wl;
    while (*p == ' ')
      p++;
  }
  int lines = line[1][0] ? 2 : 1;
  for (int i = 0; i < lines; i++)
    text(cv, x, y + i * (int)(px * 1.15f), px, color, 1, line[i], 0);
}

/* ------------------------------------------------------------ the base */
static uint32_t hash(uint32_t x, uint32_t y) {
  uint32_t h = x * 374761393u + y * 668265263u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return h ^ (h >> 16);
}

static void panel(uint32_t *cv) {
  /* shadow under the panel */
  for (int k = 1; k <= 10; k++)
    fill(cv, PX0 + k, PY0 + k, PX1 + k, PY1 + k, rgba(0, 0, 0, 255), 10);
  /* stone frame: grey, lighter at the top left */
  for (int y = PY0; y < PY1; y++)
    for (int x = PX0; x < PX1; x++) {
      int in = x >= PX0 + FRAME && x < PX1 - FRAME && y >= PY0 + FRAME && y < PY1 - FRAME;
      uint32_t *d = &cv[y * MG_W + x];
      int n = (int)(hash(x, y) & 15) - 8;
      if (!in) {
        int edge = (x < PX0 + 2 || y < PY0 + 2) ? 30 : (x >= PX1 - 2 || y >= PY1 - 2) ? -40 : 0;
        int v = 128 + edge + n;
        *d = rgba(v, v - 2, v - 8, 255);
        continue;
      }
      /* parchment: warm, darker toward the edges, a little grain and mottling */
      float u = (float)(x - PX0) / (PX1 - PX0) - 0.5f, w = (float)(y - PY0) / (PY1 - PY0) - 0.5f;
      float vig = 1.0f - 0.55f * (u * u * 2.2f + w * w * 1.6f);
      float mot = 0.06f * sinf(x * 0.021f + sinf(y * 0.013f) * 2.0f) * cosf(y * 0.017f + x * 0.004f);
      float k = vig + mot;
      int r = (int)(222 * k) + n / 2, g = (int)(201 * k) + n / 2, b = (int)(150 * k) + n / 3;
      *d = rgba(r, g, b, 255);
    }
  /* a dark line inside the frame, and the corner ornaments' squares */
  for (int t = 0; t < 2; t++) {
    fill(cv, PX0 + FRAME + t, PY0 + FRAME, PX0 + FRAME + t + 1, PY1 - FRAME, rgba(60, 44, 22, 255), 200);
    fill(cv, PX1 - FRAME - t - 1, PY0 + FRAME, PX1 - FRAME - t, PY1 - FRAME, rgba(60, 44, 22, 255), 200);
    fill(cv, PX0 + FRAME, PY0 + FRAME + t, PX1 - FRAME, PY0 + FRAME + t + 1, rgba(60, 44, 22, 255), 200);
    fill(cv, PX0 + FRAME, PY1 - FRAME - t - 1, PX1 - FRAME, PY1 - FRAME - t, rgba(60, 44, 22, 255), 200);
  }
  static const int cx[2] = {PX0 + 3, PX1 - 23}, cy[2] = {PY0 + 3, PY1 - 23};
  for (int i = 0; i < 2; i++)
    for (int j = 0; j < 2; j++) {
      fill(cv, cx[i], cy[j], cx[i] + 20, cy[j] + 20, rgba(70, 68, 64, 255), 255);
      fill(cv, cx[i] + 3, cy[j] + 3, cx[i] + 17, cy[j] + 17, rgba(160, 156, 148, 255), 255);
      fill(cv, cx[i] + 7, cy[j] + 7, cx[i] + 13, cy[j] + 13, rgba(50, 48, 44, 255), 255);
    }
}

#define LOGO_Y 52
#define LOGO_MAXW 430
#define LOGO_MAXH 118

int mg_init(const MgImage *bg, const MgImage *logo, const char *title, const char *version) {
  if (!g_base)
    g_base = malloc((size_t)MG_W * MG_H * 4);
  if (!g_canvas)
    g_canvas = malloc((size_t)MG_W * MG_H * 4);
  if (!g_base || !g_canvas)
    return -1;
  if (!g_font_ok)
    g_font_ok = stbtt_InitFont(&g_font, wb_menu_font, stbtt_GetFontOffsetForIndex(wb_menu_font, 0)) != 0;

  /* the background, cover-scaled; or a wash in its colours */
  if (bg && bg->px) {
    float s = fmaxf((float)MG_W / bg->w, (float)MG_H / bg->h);
    float ox = (bg->w - MG_W / s) / 2, oy = (bg->h - MG_H / s) / 2;
    for (int y = 0; y < MG_H; y++)
      for (int x = 0; x < MG_W; x++)
        g_base[y * MG_W + x] = sample(bg, ox + (x + 0.5f) / s - 0.5f, oy + (y + 0.5f) / s - 0.5f) | 0xFF000000u;
  } else {
    for (int y = 0; y < MG_H; y++)
      for (int x = 0; x < MG_W; x++) {
        float u = (float)x / MG_W, v = (float)y / MG_H;
        float k = 0.55f + 0.45f * u - 0.25f * (v - 0.4f) * (v - 0.4f);
        int n = (int)(hash(x, y) & 7) - 4;
        g_base[y * MG_W + x] = rgba((int)(70 * k) + n, (int)(84 * k) + n, (int)(58 * k) + n, 255);
      }
  }
  panel(g_base);

  /* the logo, or the title in letters */
  if (logo && logo->px) {
    float s = fminf((float)LOGO_MAXW / logo->w, (float)LOGO_MAXH / logo->h);
    int w = (int)(logo->w * s), h = (int)(logo->h * s), x0 = (PX0 + PX1) / 2 - w / 2, y0 = LOGO_Y;
    for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++) {
        uint32_t c = sample(logo, (x + 0.5f) / s - 0.5f, (y + 0.5f) / s - 0.5f);
        blend(&g_base[(y0 + y) * MG_W + x0 + x], c, A_(c));
      }
  } else if (title) {
    text(g_base, (PX0 + PX1) / 2, LOGO_Y + 70, 54, rgba(92, 66, 30, 255), 1, title, 0);
  }
  if (version)
    text(g_base, INX1 - 6, LOGO_Y + LOGO_MAXH + 18, 19, rgba(92, 66, 30, 255), 2, version, 0);
  return 0;
}

void mg_shutdown(void) {
  free(g_base);
  free(g_canvas);
  g_base = g_canvas = NULL;
}

/* ------------------------------------------------------------ the rows */
#define ROWS_Y 206
#define ROW_H 25

const uint32_t *mg_draw(const MgView *v) {
  memcpy(g_canvas, g_base, (size_t)MG_W * MG_H * 4);
  const uint32_t ink = rgba(48, 32, 14, 255), sel_ink = rgba(132, 26, 10, 255);
  int y = ROWS_Y;
  for (int i = 0; i < v->nrows; i++) {
    const MgRow *r = &v->rows[i];
    int me = i == v->sel;
    if (r->kind == 2)
      y += 8; /* a little room before "quit" */
    if (me)
      fill(g_canvas, INX0 - 6, y - 21, INX1 + 6, y + 7, rgba(90, 58, 20, 255), 60);
    if (r->kind) { /* start / quit: centred, larger */
      text(g_canvas, (PX0 + PX1) / 2, y, 27, me ? sel_ink : ink, 1, r->label, 0);
      y += ROW_H + (r->kind == 1 ? 10 : 0);
      continue;
    }
    text(g_canvas, INX0, y, 22, me ? sel_ink : ink, 0, r->label, 0);
    if (r->value) {
      char buf[160];
      if (me)
        snprintf(buf, sizeof buf, "\xE2\x80\xB9 %s \xE2\x80\xBA", r->value); /* ‹ value › */
      else
        snprintf(buf, sizeof buf, "%s", r->value);
      text(g_canvas, INX1, y, 22, me ? sel_ink : rgba(70, 50, 24, 255), 2, buf, 0);
    }
    y += ROW_H;
  }
  /* the selected option's help, at the foot of the panel */
  if (v->help)
    text_wrapped(g_canvas, (PX0 + PX1) / 2, PY1 - FRAME - 40, INX1 - INX0, 19, rgba(80, 56, 26, 255), v->help);
  /* the buttons, over the picture at the right */
  if (v->footer) {
    int cx = (PX1 + MG_W) / 2;
    fill(g_canvas, PX1 + 20, MG_H - 58, MG_W - 16, MG_H - 14, rgba(0, 0, 0, 255), 110);
    text(g_canvas, cx, MG_H - 30, 19, rgba(240, 228, 196, 255), 1, v->footer, 0);
    if (v->note)
      text(g_canvas, cx, MG_H - 68, 17, rgba(240, 228, 196, 255), 1, v->note, 1);
  }
  return g_canvas;
}

void mg_to_565(uint16_t *dst, int stride) {
  static const int bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  for (int y = 0; y < MG_H; y++) {
    const uint32_t *s = g_canvas + (size_t)y * MG_W;
    uint16_t *d = dst + (size_t)y * stride;
    for (int x = 0; x < MG_W; x++) {
      uint32_t c = s[x];
      int t = bayer[y & 3][x & 3];
      int r = R_(c) + (t >> 1), g = G_(c) + (t >> 2), b = B_(c) + (t >> 1);
      if (r > 255) r = 255;
      if (g > 255) g = 255;
      if (b > 255) b = 255;
      d[x] = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
    }
  }
}
