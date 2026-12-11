/* wb_obb.c -- the expansion files: extracted once, then "mounted".
 *
 * On a phone the game (or its Java side, mount_obb_files) asks Android to
 * mount each OBB, a FAT image, and reads the files under the mount point
 * it is given: CommonRes/, Sounds/, Textures/, music/ from the main one;
 * Modules/, Data/, GLShaders*, languages/ from the patch. Here the setup
 * extracts each image into <game folder>/obb/main and obb/patch (wb_fat.c),
 * and the storage manager below answers every mount at once with that
 * folder, as an Android path (/sdcard/Android/obb/<pkg>/main), which the
 * runtime's path rules turn back into the folder (dcr_path.c).
 *
 * An image is extracted again when it changes (its size or its first 64 KB:
 * the .setup stamp), into <folder>.part, renamed only when complete. With
 * config.ini's keep_obb_files off, each image is then emptied (0 bytes, same
 * name): the game checks that the file exists before it mounts it, and an
 * empty one with a stamp means "already extracted". MIT.
 */
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "dcr_setup.h"
#include "error.h"
#include "util.h"

#include "wb.h"

typedef struct {
  const char *obb;     /* file name in <root>/obb/ */
  const char *dir;     /* folder under <root> */
  const char *key;     /* .setup stamp key */
  const char *what;    /* the bar's text */
} ObbSpec;

static const ObbSpec k_obbs[2] = {
    {WB_OBB_MAIN, WB_OBB_MAIN_DIR, "obb_main", "Extracting the main OBB (once)"},
    {WB_OBB_PATCH, WB_OBB_PATCH_DIR, "obb_patch", "Extracting the patch OBB (once)"},
};

/* ---------------------------------------------------------------- files */
static int is_dir(const char *p) {
  struct stat st;
  return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

/* rm -r, for an old or half-made extraction. */
static void remove_tree(const char *path, int depth) {
  DIR *d = depth < 32 ? opendir(path) : NULL;
  if (d) {
    struct dirent *e;
    char sub[768];
    while ((e = readdir(d)) != NULL) {
      if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
        continue;
      snprintf(sub, sizeof sub, "%s/%s", path, e->d_name);
      if (is_dir(sub))
        remove_tree(sub, depth + 1);
      else
        unlink(sub);
    }
    closedir(d);
  }
  rmdir(path);
}

/* The CRC of an image's first 64 KB (its boot sector and FAT start). */
static unsigned long head_crc(const char *path) {
  FILE *f = fopen(path, "rb");
  if (!f)
    return 0;
  uint8_t *buf = malloc(65536);
  size_t n = buf ? fread(buf, 1, 65536, f) : 0;
  fclose(f);
  unsigned long crc = buf ? (unsigned long)mz_crc32(MZ_CRC32_INIT, buf, n) : 0;
  free(buf);
  return crc;
}

/* ---------------------------------------------------------------- setup */
static uint64_t g_sizes[2];

static int extract_one(int i, int p0, int p1) {
  const ObbSpec *s = &k_obbs[i];
  char img[512], dir[512], part[520];
  char rel[96];
  snprintf(rel, sizeof rel, "obb/%s", s->obb);
  rt_root_path(img, sizeof img, rel);
  rt_root_path(dir, sizeof dir, s->dir);
  snprintf(part, sizeof part, "%s.part", dir);

  long size = rt_file_size(img);
  unsigned long crc = 0, ssize = 0;
  int stamped = rt_setup_stamp_get(s->key, &crc, &ssize);
  if (size == 0 && stamped && is_dir(dir))
    return 0; /* emptied after an earlier extraction (keep_obb_files off) */
  if (size < 0) {
    if (stamped && is_dir(dir)) {
      debugPrintf("[obb] %s is gone; using the files extracted from it before\n", s->obb);
      return 0;
    }
    fatal_error("%s is missing.\n\nCopy the two OBB files of your Warband " WB_VERSION " (as they are, not\n"
                "extracted) to /switch/" PORT_NAME "/obb/:\n  " WB_OBB_MAIN "\n  " WB_OBB_PATCH,
                s->obb);
  }
  unsigned long hc = head_crc(img);
  if (stamped && crc == hc && ssize == (unsigned long)size && is_dir(dir))
    return 0;

  debugPrintf("[obb] %s: %ld bytes, extracting to %s\n", s->obb, size, s->dir);
  remove_tree(part, 0);
  uint64_t bytes = 0;
  if (wb_fat_extract(img, part, s->what, p0, p1, &bytes) != 0) {
    remove_tree(part, 0);
    fatal_error("%s could not be extracted (see debug.log).\n\n"
                "Is it the file from your Warband " WB_VERSION " install, copied whole?\n"
                "Is there room on the SD card (about as much again as the OBB)?",
                s->obb);
  }
  remove_tree(dir, 0);
  if (rename(part, dir) != 0)
    fatal_error("Could not rename %s to %s (errno %d).", part, dir, errno);
  rt_setup_stamp_set(s->key, hc, (unsigned long)size);
  rt_setup_stamp_save();
  g_sizes[i] = bytes;

  if (!g_wb_cfg.obb_keep) {
    FILE *f = fopen(img, "wb"); /* emptied, not removed: the game looks for it */
    if (f)
      fclose(f);
    rt_setup_stamp_set(s->key, hc, 0);
    rt_setup_stamp_save();
    debugPrintf("[obb] %s emptied (keep_obb_files = false)\n", s->obb);
  }
  return 1;
}

/* The bar: main takes nine tenths of the step (708 of 795 MB). */
void wb_setup_obb(RtSetupCtx *ctx) {
  int mid = ctx->p0 + (ctx->p1 - ctx->p0) * 9 / 10;
  extract_one(0, ctx->p0, mid);
  extract_one(1, mid, ctx->p1);
}

const char *wb_obb_mount_path(int patch) {
  return patch ? WB_OBB_ANDROID "patch" : WB_OBB_ANDROID "main";
}

/* ======================================================= AStorageManager
 * libandroid's OBB API, as the game uses it: mountObb(path, key NULL,
 * callback, data) then, in the callback or later, getMountedObbPath(path).
 * Every image is "mounted" from the start (the setup extracted it), so
 * isObbMounted says yes and a mount reports MOUNTED at once, on the caller's
 * thread (the game frees the callback's data right after mountObb returns:
 * a later call could not use it). */
enum { AOBB_STATE_MOUNTED = 1, AOBB_STATE_UNMOUNTED = 2 };
typedef void (*obb_cb)(const char *filename, int32_t state, void *data);

static int g_storage_manager;

static int which_obb(const char *filename) {
  const char *b = filename ? strrchr(filename, '/') : NULL;
  b = b ? b + 1 : filename ? filename : "";
  return !strncmp(b, "patch.", 6) ? 1 : 0;
}

void *b_AStorageManager_new(void) { return &g_storage_manager; }
void b_AStorageManager_delete(void *mgr) { (void)mgr; }

void b_AStorageManager_mountObb(void *mgr, const char *filename, const char *key, obb_cb cb, void *data) {
  (void)mgr, (void)key;
  debugPrintf("[obb] mount %s -> %s\n", filename ? filename : "(null)", wb_obb_mount_path(which_obb(filename)));
  if (cb)
    cb(filename, AOBB_STATE_MOUNTED, data);
}

void b_AStorageManager_unmountObb(void *mgr, const char *filename, const int force, obb_cb cb, void *data) {
  (void)mgr, (void)force;
  if (cb)
    cb(filename, AOBB_STATE_UNMOUNTED, data);
}

int b_AStorageManager_isObbMounted(void *mgr, const char *filename) {
  (void)mgr, (void)filename;
  return 1;
}

const char *b_AStorageManager_getMountedObbPath(void *mgr, const char *filename) {
  (void)mgr;
  return wb_obb_mount_path(which_obb(filename));
}
