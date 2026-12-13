/* wb_image.c -- JPEG and PNG files as RGBA (stb_image, public domain), for
 * the settings screen's pictures (built in, or the player's own: wb_menu.c).
 * MIT. */
#include <stddef.h>

#include "util.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_GIF
#define STBI_NO_THREAD_LOCALS
#pragma GCC diagnostic ignored "-Wunused-function"
#include "stb_image.h"

/* RGBA bytes (R first), w x h; NULL with a line in the log when not. Pictures
 * past 4096 x 4096 are refused (the memory the game needs next). */
unsigned char *wb_image_load(const char *path, int *w, int *h) {
  int n;
  if (!stbi_info(path, w, h, &n) || *w <= 0 || *h <= 0 || (long long)*w * *h > 4096LL * 4096) {
    debugPrintf("[menu] %s: not a picture this reads (JPEG/PNG up to 4096x4096)\n", path);
    return NULL;
  }
  unsigned char *px = stbi_load(path, w, h, &n, 4);
  if (!px)
    debugPrintf("[menu] %s: %s\n", path, stbi_failure_reason());
  return px;
}

/* The same from a file's bytes in memory (the built-in pictures). */
unsigned char *wb_image_load_mem(const unsigned char *buf, int len, int *w, int *h) {
  int n;
  if (!stbi_info_from_memory(buf, len, w, h, &n) || *w <= 0 || *h <= 0 || (long long)*w * *h > 4096LL * 4096)
    return NULL;
  unsigned char *px = stbi_load_from_memory(buf, len, w, h, &n, 4);
  if (!px)
    debugPrintf("[menu] built-in picture: %s\n", stbi_failure_reason());
  return px;
}

void wb_image_free(void *px) { stbi_image_free(px); }
