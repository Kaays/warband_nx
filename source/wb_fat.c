/* wb_fat.c -- a read-only FAT12/16/32 reader: every file of an OBB image
 * written out to a folder.
 *
 * Warband's OBBs are FAT images (made with Android's jobb tool, OEM name
 * "fat32lib"), which a phone mounts (AStorageManager_mountObb). Here the
 * setup extracts each once (wb_obb.c). An image is the boot sector, the FATs,
 * on FAT12/16 a fixed root directory, then the clusters; jobb appends a
 * 56-byte OBB footer after the last sector, which nothing here reads.
 *
 * Long file names (VFAT) are read; a short name stands alone when no long
 * one precedes it (with its lower-case flags, as Windows writes them). File
 * data is read in runs of consecutive clusters, up to 1 MB at a time. MIT.
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "dcr_setup.h"
#include "util.h"

#include "wb.h"

#define RUN_BYTES (1u << 20)
#define MAX_DEPTH 24

typedef struct {
  FILE *f;
  uint32_t bps, spc, clus_bytes;
  uint32_t fat_start, fat_bytes;   /* first FAT: sector, size */
  uint32_t root_start, root_ents;  /* FAT12/16 fixed root */
  uint32_t data_start;             /* sector of cluster 2 */
  uint32_t nclus, root_clus;
  int type;                        /* 12, 16, 32 */
  uint8_t *fat;
  uint8_t *buf;                    /* RUN_BYTES */
  uint64_t total, done;
  const char *what;
  int p0, p1;
  unsigned files, dirs;
} Fat;

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static int read_at(Fat *fs, uint64_t off, void *dst, size_t n) {
  if (off > 0x7FFFFFFFull || fseek(fs->f, (long)off, SEEK_SET) != 0)
    return -1; /* the OBBs are well under 2 GB */
  return fread(dst, 1, n, fs->f) == n ? 0 : -1;
}

static uint32_t fat_next(const Fat *fs, uint32_t c) {
  switch (fs->type) {
  case 32:
    return (uint64_t)c * 4 + 4 <= fs->fat_bytes ? le32(fs->fat + c * 4) & 0x0FFFFFFFu : 0x0FFFFFFFu;
  case 16:
    return (uint64_t)c * 2 + 2 <= fs->fat_bytes ? le16(fs->fat + c * 2) : 0xFFFFu;
  default: {
    uint32_t o = c + c / 2;
    if (o + 2 > fs->fat_bytes)
      return 0xFFFu;
    uint16_t v = le16(fs->fat + o);
    return c & 1 ? v >> 4 : v & 0xFFFu;
  }
  }
}

/* A cluster number that is data (not free, bad or the chain's end). */
static int clus_ok(const Fat *fs, uint32_t c) { return c >= 2 && c < fs->nclus + 2; }

static uint64_t clus_off(const Fat *fs, uint32_t c) {
  return ((uint64_t)fs->data_start + (uint64_t)(c - 2) * fs->spc) * fs->bps;
}

/* A directory's raw entries, malloc'd (*n entries of 32 bytes). */
static uint8_t *read_dir(Fat *fs, uint32_t first, int fixed_root, uint32_t *n) {
  *n = 0;
  if (fixed_root) {
    size_t len = (size_t)fs->root_ents * 32;
    uint8_t *d = malloc(len ? len : 1);
    if (!d || read_at(fs, (uint64_t)fs->root_start * fs->bps, d, len) != 0) {
      free(d);
      return NULL;
    }
    *n = fs->root_ents;
    return d;
  }
  size_t cap = 0, len = 0;
  uint8_t *d = NULL;
  uint32_t c = first, guard = 0;
  while (clus_ok(fs, c) && guard++ <= fs->nclus) {
    if (len + fs->clus_bytes > cap) {
      cap = cap ? cap * 2 : fs->clus_bytes * 4;
      uint8_t *nd = realloc(d, cap);
      if (!nd) {
        free(d);
        return NULL;
      }
      d = nd;
    }
    if (read_at(fs, clus_off(fs, c), d + len, fs->clus_bytes) != 0) {
      free(d);
      return NULL;
    }
    len += fs->clus_bytes;
    c = fat_next(fs, c);
  }
  *n = (uint32_t)(len / 32);
  return d ? d : malloc(1);
}

/* UTF-16 (a long name's pieces) to UTF-8. */
static void put_utf8(char *out, size_t cap, size_t *pos, uint32_t ch) {
  char tmp[4];
  size_t k;
  if (ch < 0x80) {
    tmp[0] = (char)ch;
    k = 1;
  } else if (ch < 0x800) {
    tmp[0] = (char)(0xC0 | ch >> 6);
    tmp[1] = (char)(0x80 | (ch & 0x3F));
    k = 2;
  } else {
    tmp[0] = (char)(0xE0 | ch >> 12);
    tmp[1] = (char)(0x80 | (ch >> 6 & 0x3F));
    tmp[2] = (char)(0x80 | (ch & 0x3F));
    k = 3;
  }
  if (*pos + k < cap) {
    memcpy(out + *pos, tmp, k);
    *pos += k;
  }
}

/* The 8.3 name of an entry, with its lower-case flags (byte 12). */
static void short_name(const uint8_t *e, char *out, size_t cap) {
  size_t p = 0;
  int lower_base = e[12] & 0x08, lower_ext = e[12] & 0x10;
  for (int i = 0; i < 8 && e[i] != ' '; i++) {
    char ch = (char)(i == 0 && e[0] == 0x05 ? 0xE5 : e[i]);
    if (lower_base && ch >= 'A' && ch <= 'Z')
      ch = (char)(ch - 'A' + 'a');
    if (p + 1 < cap)
      out[p++] = ch;
  }
  if (e[8] != ' ' && p + 1 < cap)
    out[p++] = '.';
  for (int i = 8; i < 11 && e[i] != ' '; i++) {
    char ch = (char)e[i];
    if (lower_ext && ch >= 'A' && ch <= 'Z')
      ch = (char)(ch - 'A' + 'a');
    if (p + 1 < cap)
      out[p++] = ch;
  }
  out[p] = 0;
}

static void progress(Fat *fs) {
  if (fs->what)
    rt_setup_progress_in(fs->what, fs->p0, fs->p1, fs->done, fs->total ? fs->total : 1);
}

/* One file: its cluster chain, in runs of consecutive clusters. */
static int copy_file(Fat *fs, uint32_t first, uint32_t size, const char *dst) {
  FILE *out = fopen(dst, "wb");
  if (!out) {
    debugPrintf("[obb] cannot write %s (errno %d)\n", dst, errno);
    return -1;
  }
  uint32_t left = size, c = first, guard = 0;
  int rc = 0;
  while (left > 0) {
    if (!clus_ok(fs, c) || guard > fs->nclus) {
      debugPrintf("[obb] %s: the cluster chain ends %u bytes early\n", dst, left);
      rc = -1;
      break;
    }
    /* a run: c, c+1, ... while the chain goes on in order and fits the buffer */
    uint32_t run = 1;
    uint32_t want = (left + fs->clus_bytes - 1) / fs->clus_bytes;
    uint32_t maxrun = RUN_BYTES / fs->clus_bytes;
    uint32_t last = c;
    while (run < want && run < maxrun) {
      uint32_t nx = fat_next(fs, last);
      if (nx != last + 1)
        break;
      last = nx;
      run++;
    }
    guard += run;
    uint32_t bytes = run * fs->clus_bytes;
    if (bytes > left)
      bytes = left;
    if (read_at(fs, clus_off(fs, c), fs->buf, bytes) != 0 || fwrite(fs->buf, 1, bytes, out) != bytes) {
      debugPrintf("[obb] %s: read or write failed (errno %d)\n", dst, errno);
      rc = -1;
      break;
    }
    left -= bytes;
    fs->done += bytes;
    progress(fs);
    c = fat_next(fs, last);
  }
  if (fclose(out) != 0)
    rc = -1;
  return rc;
}

/* A directory's files and folders; with `dst` NULL only counts the bytes. */
static int walk(Fat *fs, uint32_t first, int fixed_root, const char *dst, int depth) {
  if (depth > MAX_DEPTH)
    return 0;
  uint32_t n;
  uint8_t *d = read_dir(fs, first, fixed_root, &n);
  if (!d) {
    debugPrintf("[obb] a directory could not be read\n");
    return -1;
  }
  uint16_t lfn[260];
  int lfn_len = 0, lfn_ok = 0;
  int rc = 0;
  for (uint32_t i = 0; i < n && rc == 0; i++) {
    const uint8_t *e = d + (size_t)i * 32;
    if (e[0] == 0x00)
      break;
    if (e[0] == 0xE5) {
      lfn_ok = 0;
      continue;
    }
    if (e[11] == 0x0F) { /* a long name's piece: the last piece comes first */
      int ord = e[0] & 0x3F;
      if (e[0] & 0x40) {
        memset(lfn, 0, sizeof lfn);
        lfn_len = 0;
        lfn_ok = 1;
      }
      if (ord < 1 || ord > 20) {
        lfn_ok = 0;
        continue;
      }
      static const int offs[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
      for (int k = 0; k < 13; k++) {
        int at = (ord - 1) * 13 + k;
        uint16_t ch = le16(e + offs[k]);
        if (at < 259) {
          lfn[at] = ch;
          if (ch && ch != 0xFFFF && at + 1 > lfn_len)
            lfn_len = at + 1;
        }
      }
      continue;
    }
    if (e[11] & 0x08) { /* volume label */
      lfn_ok = 0;
      continue;
    }
    char name[300];
    if (lfn_ok && lfn_len > 0) {
      size_t p = 0;
      for (int k = 0; k < lfn_len && lfn[k] && lfn[k] != 0xFFFF; k++)
        put_utf8(name, sizeof name, &p, lfn[k]);
      name[p] = 0;
    } else {
      short_name(e, name, sizeof name);
    }
    lfn_ok = 0;
    if (!strcmp(name, ".") || !strcmp(name, "..") || !name[0])
      continue;
    if (strchr(name, '/') || strchr(name, '\\'))
      continue; /* never a path */
    uint32_t clus = (uint32_t)le16(e + 20) << 16 | le16(e + 26);
    if (fs->type != 32)
      clus &= 0xFFFF;
    uint32_t size = le32(e + 28);
    char path[768];
    if (dst)
      snprintf(path, sizeof path, "%s/%s", dst, name);
    if (e[11] & 0x10) {
      if (dst) {
        if (mkdir(path, 0777) != 0 && errno != EEXIST) {
          debugPrintf("[obb] cannot make %s (errno %d)\n", path, errno);
          rc = -1;
          break;
        }
        fs->dirs++;
      }
      if (clus_ok(fs, clus))
        rc = walk(fs, clus, 0, dst ? path : NULL, depth + 1);
    } else if (dst) {
      if (size == 0 || clus_ok(fs, clus)) {
        if (size == 0) {
          FILE *z = fopen(path, "wb");
          if (z)
            fclose(z);
        } else {
          rc = copy_file(fs, clus, size, path);
        }
        fs->files++;
      }
    } else {
      fs->total += size;
    }
  }
  free(d);
  return rc;
}

int wb_fat_extract(const char *img, const char *dst, const char *what, int p0, int p1, uint64_t *bytes) {
  Fat fs;
  memset(&fs, 0, sizeof fs);
  fs.what = what;
  fs.p0 = p0;
  fs.p1 = p1;
  fs.f = fopen(img, "rb");
  if (!fs.f) {
    debugPrintf("[obb] %s: cannot open (errno %d)\n", img, errno);
    return -1;
  }
  uint8_t bs[512];
  int rc = -1;
  if (fread(bs, 1, sizeof bs, fs.f) != sizeof bs || bs[510] != 0x55 || bs[511] != 0xAA) {
    debugPrintf("[obb] %s: not a FAT image (no boot sector)\n", img);
    goto out;
  }
  fs.bps = le16(bs + 11);
  fs.spc = bs[13];
  uint32_t rsvd = le16(bs + 14), nfats = bs[16];
  fs.root_ents = le16(bs + 17);
  uint32_t tot = le16(bs + 19) ? le16(bs + 19) : le32(bs + 32);
  uint32_t fatsz = le16(bs + 22) ? le16(bs + 22) : le32(bs + 36);
  if ((fs.bps != 512 && fs.bps != 1024 && fs.bps != 2048 && fs.bps != 4096) || !fs.spc ||
      (fs.spc & (fs.spc - 1)) || !nfats || !fatsz || !tot) {
    debugPrintf("[obb] %s: not a FAT image (bps %u, spc %u, fats %u, fatsz %u)\n", img, fs.bps, fs.spc, nfats,
                fatsz);
    goto out;
  }
  uint32_t root_secs = (fs.root_ents * 32 + fs.bps - 1) / fs.bps;
  fs.fat_start = rsvd;
  fs.fat_bytes = fatsz * fs.bps;
  fs.root_start = rsvd + nfats * fatsz;
  fs.data_start = fs.root_start + root_secs;
  fs.clus_bytes = fs.spc * fs.bps;
  fs.nclus = tot > fs.data_start ? (tot - fs.data_start) / fs.spc : 0;
  fs.type = fs.nclus < 4085 ? 12 : fs.nclus < 65525 ? 16 : 32;
  fs.root_clus = fs.type == 32 ? le32(bs + 44) : 0;
  debugPrintf("[obb] %s: FAT%d, %u clusters of %u bytes\n", strrchr(img, '/') ? strrchr(img, '/') + 1 : img,
              fs.type, fs.nclus, fs.clus_bytes);

  fs.fat = malloc(fs.fat_bytes);
  fs.buf = malloc(RUN_BYTES);
  if (!fs.fat || !fs.buf || read_at(&fs, (uint64_t)fs.fat_start * fs.bps, fs.fat, fs.fat_bytes) != 0) {
    debugPrintf("[obb] %s: the FAT could not be read\n", img);
    goto out;
  }
  int fixed = fs.type != 32;
  if (walk(&fs, fs.root_clus, fixed, NULL, 0) != 0) /* the total, for the bar */
    goto out;
  rt_mkdirs(dst);
  if (walk(&fs, fs.root_clus, fixed, dst, 0) != 0)
    goto out;
  debugPrintf("[obb] %u files, %u folders, %llu bytes\n", fs.files, fs.dirs, (unsigned long long)fs.done);
  if (bytes)
    *bytes = fs.done;
  rc = 0;
out:
  free(fs.fat);
  free(fs.buf);
  fclose(fs.f);
  return rc;
}
