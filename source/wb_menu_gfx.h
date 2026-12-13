/* wb_menu_gfx.h -- the settings screen's picture (wb_menu_gfx.c): drawn in
 * memory, RGBA, 1280 x 720, the way the game's main menu looks -- its
 * painting behind, a parchment panel at the left with the game's logo --
 * from the player's own game files when the OBBs have been extracted.
 * Plain C, no libnx: the same file builds on a PC for a look at it. MIT. */
#ifndef WB_MENU_GFX_H
#define WB_MENU_GFX_H
#include <stdint.h>

#define MG_W 1280
#define MG_H 720

typedef struct {
  uint32_t *px; /* RGBA, 0xAABBGGRR (little-endian R first) */
  int w, h;
} MgImage;

/* A .dds (DXT1, DXT3, DXT5 or 32/24-bit uncompressed; the first mip) as
 * RGBA. 0 on success; *what gets a line for the log either way. */
int mg_load_dds(const char *path, MgImage *out, char *what, int cap);
void mg_free(MgImage *img);

/* The picture behind the text, once: the background (cover-scaled; NULL:
 * a dark green wash), the panel, the logo on it (NULL: the title in
 * letters), the version under it. 0 on success. */
int mg_init(const MgImage *bg, const MgImage *logo, const char *title, const char *version);

/* The canvases freed (mg_init again before another mg_draw). */
void mg_shutdown(void);

typedef struct {
  const char *label, *value; /* value NULL: an action row (start, quit) */
  int kind;                  /* 0 option, 1 start, 2 quit */
} MgRow;

typedef struct {
  const MgRow *rows;
  int nrows, sel;
  const char *help;   /* the selected row's, or NULL */
  const char *footer; /* the buttons */
  const char *note;   /* or NULL */
} MgView;

/* The screen into the canvas; the canvas (MG_W x MG_H RGBA). */
const uint32_t *mg_draw(const MgView *v);

/* The canvas as RGB565 (dithered) into dst with stride (in pixels). */
void mg_to_565(uint16_t *dst, int stride);

#endif
