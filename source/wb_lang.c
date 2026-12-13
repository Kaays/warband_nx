/* wb_lang.c -- the game's own texts in the chosen language.
 *
 * Everything the game shows by id -- menus and their options, dialog lines,
 * troop, item, party, faction, quest, skill names, game strings -- is
 * looked up in Language_Manager's table first (Game_menu::get_text,
 * Sentence::get_text, Troop::get_name ... all hash the id into it), as on
 * PC. But the Android build fills that table from three files only:
 * Language_Manager::load_csv_file reads languages/<lang>/{hints,ui,uimain}.csv
 * and never the module's Modules/Native/languages/<lang>/ files, which the
 * OBB carries (Turkish: 14 files, ~9800 lines). So only the interface was
 * translated (hardware 2026-12-13: the bottom bar and "Talk" in Turkish,
 * every menu and dialog in English).
 *
 * The table's files are all "id|text" lines. When the game opens
 * languages/<lang>/uimain.csv the first time, it is handed a file that is
 * that one followed by every module file of the language, built once in the
 * game's data folder (rebuilt if missing: delete it after changing the
 * module's files). MIT. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <switch.h>

#include "port_config.h"
#include "util.h"
#include "wb.h"

void *b_fopen(const char *path, const char *mode);
int b_fclose(void *fp);
int b_rename(const char *from, const char *to);

#define MERGED_DIR "/data/data/" PORT_PACKAGE "/files/"
#define MODULE_LANGS WB_OBB_ANDROID "patch/Modules/Native/languages/"

static const char *const k_module_files[] = {
    "game_menus", "dialogs", "game_strings", "quick_strings", "troops", "item_kinds", "item_modifiers",
    "parties", "party_templates", "factions", "quests", "skills", "info_pages", "skins",
};

static int g_done;

/* Copy src's lines to out, without a UTF-8 BOM, ending in a newline.
 * Returns the lines copied, -1 if src could not be opened. */
static int append(FILE *out, const char *src) {
  FILE *in = b_fopen(src, "rb");
  if (!in)
    return -1;
  static char line[8192];
  int n = 0, first = 1;
  while (fgets(line, sizeof line, in)) {
    char *p = line;
    if (first && (unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF)
      p += 3;
    first = 0;
    size_t len = strlen(p);
    fwrite(p, 1, len, out);
    if (len && p[len - 1] == '\n')
      n++;
  }
  /* a last line without its newline */
  fputc('\n', out);
  b_fclose(in);
  return n;
}

/* The game opens `path`: the merged file's path instead, or NULL. */
const char *wb_lang_redirect(const char *path, const char *mode) {
  if (g_done || !path || !mode || mode[0] != 'r' || !g_wb_cfg.lang || !strcmp(g_wb_cfg.lang, "en"))
    return NULL;
  char tail[64];
  snprintf(tail, sizeof tail, "languages/%s/uimain.csv", g_wb_cfg.lang);
  size_t n = strlen(path), t = strlen(tail);
  if (n < t || strcmp(path + n - t, tail) || strstr(path, "/Modules/"))
    return NULL;
  g_done = 1;

  static char merged[160];
  snprintf(merged, sizeof merged, MERGED_DIR "lang_%s_all.csv", g_wb_cfg.lang);
  FILE *probe = b_fopen(merged, "rb");
  if (probe) {
    b_fclose(probe);
    debugPrintf("[lang] %s: the game's texts too (%s)\n", tail, merged);
    return merged;
  }

  char tmp[176];
  snprintf(tmp, sizeof tmp, "%s.part", merged);
  FILE *out = b_fopen(tmp, "wb");
  if (!out) {
    debugPrintf("[lang] could not write %s: the interface alone is translated\n", merged);
    return NULL;
  }
  setvbuf(out, NULL, _IOFBF, 256 << 10);
  int total = append(out, path), files = 0;
  if (total < 0) {
    b_fclose(out);
    return NULL;
  }
  for (size_t i = 0; i < sizeof k_module_files / sizeof k_module_files[0]; i++) {
    char src[200];
    snprintf(src, sizeof src, MODULE_LANGS "%s/%s.csv", g_wb_cfg.lang, k_module_files[i]);
    int got = append(out, src);
    if (got >= 0) {
      total += got;
      files++;
    }
  }
  b_fclose(out);
  if (!files) {
    debugPrintf("[lang] no module text files under " MODULE_LANGS "%s/: the interface alone is translated\n",
                g_wb_cfg.lang);
    return NULL;
  }
  if (b_rename(tmp, merged)) {
    debugPrintf("[lang] could not name %s\n", merged);
    return NULL;
  }
  debugPrintf("[lang] %s with the module's %d text files: %d lines, in %s\n", tail, files, total, merged);
  return merged;
}
