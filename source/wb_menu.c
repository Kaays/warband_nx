/* wb_menu.c -- the settings screen before the game starts.
 *
 * On the boot console (libnx's text console, 80 x 45, which owns the
 * window until the game's renderer takes it), at the start of port_load:
 * a list of config.ini's player-facing options, changed with the D-pad /
 * left stick and A, written back to config.ini (rt_config_set /
 * rt_config_save, the runtime's settings-screen API) when the game starts.
 * Everything after it runs as if the file had said so from the start (the
 * language patch, the clocks, the buttons, the window size).
 *
 * + or "Start the game": start. "Quit": back to the HOME menu.
 * [launcher] show_menu = false skips the screen; then L or R held while the
 * game starts opens it.
 *
 * The screen speaks the chosen language: English, German, French, Spanish,
 * Polish, Czech, Hungarian or Turkish.
 * The console's font is code page 437: the texts are UTF-8 here and go out
 * as CP437 (ä ö ü ß é è à ç ñ á í ó ú ...); letters it lacks (ğ ı ş ł č ő
 * ...) are written without their marks. MIT. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>
#include <switch.h>

#include "rt_applet.h"
#include "rt_cfg.h"
#include "rt_pad.h"
#include "util.h"
#include "wb.h"
#include "wb_menu_gfx.h"

#include "dcr_setup.h" /* rt_root_path */

/* wb_image.c */
unsigned char *wb_image_load(const char *path, int *w, int *h);
void wb_image_free(void *px);

#ifndef WB_PORT_VERSION
#define WB_PORT_VERSION "1.0.0"
#endif

/* ------------------------------------------------------------- the rows */
typedef enum { K_BOOL, K_LANG, K_RES, K_BUTTONS, K_FF, K_MHZ } Kind;

typedef struct {
  const char *section, *key;
  Kind kind;
} Row;

enum {
  I_LANG, I_RES, I_INTRO, I_BUTTONS, I_FF, I_INVERT, I_TOUCH, I_CPU, I_GPU, I_RAM, I_BOOST, I_SALTY, I_OBB,
  I_MENU,
  NITEMS
};

static const Row k_rows[NITEMS] = {
    [I_LANG] = {"game", "language", K_LANG},
    [I_RES] = {"display", "resolution", K_RES},
    [I_INTRO] = {"display", "intro_video", K_BOOL},
    [I_BUTTONS] = {"controls", "button_layout", K_BUTTONS},
    [I_FF] = {"controls", "map_fast_forward", K_FF},
    [I_INVERT] = {"controls", "invert_y", K_BOOL},
    [I_TOUCH] = {"controls", "touch_screen", K_BOOL},
    [I_CPU] = {"performance", "cpu_mhz", K_MHZ},
    [I_GPU] = {"performance", "gpu_mhz", K_MHZ},
    [I_RAM] = {"performance", "ram_mhz", K_MHZ},
    [I_BOOST] = {"performance", "boost_cpu_when_loading", K_BOOL},
    [I_SALTY] = {"display", "saltynx", K_BOOL},
    [I_OBB] = {"game", "keep_obb_files", K_BOOL},
    [I_MENU] = {"launcher", "show_menu", K_BOOL},
};

/* The game's languages as each calls itself (the order of LANG_CHOICES). */
static const char *const k_lang_names[][2] = {
    {"en", "English"},          {"engb", "English (UK)"}, {"de", "Deutsch"},
    {"fr", "Français"},         {"es", "Español"},        {"pl", "Polski"},
    {"cz", "Čeština"},          {"hu", "Magyar"},         {"tr", "Türkçe"},
};

/* ------------------------------------------------------------ the texts */
typedef struct {
  const char *code; /* the game's language codes this text serves, ',' between */
  const char *title, *start, *quit, *on, *off, *footer, *note, *autos, *stock, *port, *game;
  const char *label[NITEMS], *help[NITEMS];
} Ui;

static const Ui k_ui[] = {
    {"en,engb", "Settings", "Start the game", "Quit", "On", "Off",
     "Up/Down: choose    Left/Right or A: change    +: start",
     "Changes are written to config.ini when the game starts.", "Auto", "Stock", "Port (A drop, B jump)",
     "Game (A jump, B drop)",
     {"Language", "Resolution", "Intro video", "Battle buttons", "Map: ZL+ZR speed", "Invert right stick Y",
      "Touch screen", "CPU clock", "GPU clock", "RAM clock", "CPU boost when loading", "Status Monitor FPS",
      "Keep the OBB files", "This screen at start"},
     {"The language of the game and of this screen.",
      "720, 1080, or Auto: 1080 when docked at start, 720 in handheld.",
      "The NVIDIA intro at start (+, A or B skips it).",
      "Port: A drop, B jump, X use, Y kick. Game: A jump, B drop, X kick.",
      "On the world map, ZL + ZR held run time this many times as fast.",
      "Camera up/down inverted.",
      "Touch in handheld (some screens need it: there is no cursor).",
      "Stock is the console's 1020 MHz; the port is made for it.",
      "Stock is the console's (307 MHz in handheld).",
      "Stock is the console's (1331 MHz in handheld, 1600 docked).",
      "1785 MHz only inside long frames (loading, saving).",
      "Report the frame rate to SaltyNX (Status Monitor's FPS counter).",
      "Off: each OBB is emptied after it is extracted (frees ~800 MB).",
      "Off: the game starts at once; hold L or R while it starts to come here."}},

    {"de", "Einstellungen", "Spiel starten", "Beenden", "An", "Aus",
     "Auf/Ab: wählen    Links/Rechts oder A: ändern    +: starten",
     "Änderungen werden beim Spielstart in config.ini gespeichert.", "Auto", "Stock",
     "Port (A ablegen, B Sprung)", "Spiel (A Sprung, B ablegen)",
     {"Sprache", "Auflösung", "Intro-Video", "Kampftasten", "Karte: ZL+ZR Tempo", "Rechter Stick Y invertiert",
      "Touchscreen", "CPU-Takt", "GPU-Takt", "RAM-Takt", "CPU-Boost beim Laden", "Status-Monitor-FPS",
      "OBB-Dateien behalten", "Dieser Bildschirm beim Start"},
     {"Die Sprache des Spiels und dieses Bildschirms.",
      "720, 1080 oder Auto: 1080 im Dock beim Start, 720 im Handheld-Modus.",
      "Das NVIDIA-Intro beim Start (+, A oder B überspringt es).",
      "Port: A ablegen, B Sprung, X benutzen, Y Tritt. Spiel: A Sprung, B ablegen.",
      "Auf der Weltkarte läuft die Zeit mit ZL + ZR so viel schneller.",
      "Kamera hoch/runter umgekehrt.",
      "Touch im Handheld-Modus (manche Bildschirme brauchen ihn: kein Cursor).",
      "Stock ist der Konsolentakt von 1020 MHz; der Port ist dafür gemacht.",
      "Stock ist der Konsolentakt (307 MHz im Handheld-Modus).",
      "Stock ist der Konsolentakt (1331 MHz im Handheld, 1600 im Dock).",
      "1785 MHz nur in langen Frames (Laden, Speichern).",
      "Bildrate an SaltyNX melden (FPS-Anzeige von Status Monitor).",
      "Aus: jede OBB wird nach dem Entpacken geleert (spart ~800 MB).",
      "Aus: das Spiel startet sofort; L oder R beim Start halten führt hierher."}},

    {"fr", "Paramètres", "Lancer le jeu", "Quitter", "Oui", "Non",
     "Haut/Bas : choisir    Gauche/Droite ou A : modifier    + : lancer",
     "Les changements sont écrits dans config.ini au lancement du jeu.", "Auto", "Stock",
     "Port (A lâcher, B sauter)", "Jeu (A sauter, B lâcher)",
     {"Langue", "Résolution", "Vidéo d'introduction", "Touches de combat", "Carte : vitesse ZL+ZR",
      "Stick droit Y inversé", "Écran tactile", "Fréquence CPU", "Fréquence GPU", "Fréquence RAM", "Boost CPU au chargement",
      "FPS de Status Monitor", "Garder les fichiers OBB", "Cet écran au démarrage"},
     {"La langue du jeu et de cet écran.",
      "720, 1080 ou Auto : 1080 sur la station au démarrage, 720 en portable.",
      "L'intro NVIDIA au démarrage (+, A ou B la passe).",
      "Port : A lâcher, B sauter, X utiliser, Y pied. Jeu : A sauter, B lâcher.",
      "Sur la carte du monde, ZL + ZR maintenus accélèrent le temps d'autant.",
      "Haut/bas de la caméra inversé.",
      "Tactile en mode portable (certains écrans en ont besoin : pas de curseur).",
      "Stock : les 1020 MHz de la console ; le port est fait pour.",
      "Stock : celle de la console (307 MHz en portable).",
      "Stock : celle de la console (1331 MHz en portable, 1600 sur station).",
      "1785 MHz seulement pendant les longues images (chargement, sauvegarde).",
      "Envoyer les images par seconde à SaltyNX (compteur de Status Monitor).",
      "Non : chaque OBB est vidé après extraction (libère ~800 Mo).",
      "Non : le jeu démarre aussitôt ; maintenez L ou R au démarrage pour venir."}},

    {"es", "Ajustes", "Iniciar el juego", "Salir", "Sí", "No",
     "Arriba/Abajo: elegir    Izquierda/Derecha o A: cambiar    +: iniciar",
     "Los cambios se guardan en config.ini al iniciar el juego.", "Auto", "Stock",
     "Port (A soltar, B saltar)", "Juego (A saltar, B soltar)",
     {"Idioma", "Resolución", "Vídeo de introducción", "Botones de combate", "Mapa: velocidad ZL+ZR",
      "Invertir Y del stick derecho", "Pantalla táctil", "Frecuencia de CPU", "Frecuencia de GPU", "Frecuencia de RAM", 
      "Impulso de CPU al cargar", "FPS de Status Monitor", "Conservar los archivos OBB",
      "Esta pantalla al iniciar"},
     {"El idioma del juego y de esta pantalla.",
      "720, 1080 o Auto: 1080 en la base al iniciar, 720 en modo portátil.",
      "La intro de NVIDIA al iniciar (+, A o B la saltan).",
      "Port: A soltar, B saltar, X usar, Y patada. Juego: A saltar, B soltar.",
      "En el mapa del mundo, ZL + ZR pulsados aceleran el tiempo tantas veces.",
      "Cámara arriba/abajo invertida.",
      "Táctil en modo portátil (algunas pantallas la necesitan: no hay cursor).",
      "Stock son los 1020 MHz de la consola; el port está hecho para ello.",
      "Stock es la de la consola (307 MHz en modo portátil).",
      "Stock es la de la consola (1331 MHz en portátil, 1600 en la base).",
      "1785 MHz solo en fotogramas largos (carga, guardado).",
      "Enviar los fotogramas por segundo a SaltyNX (contador de Status Monitor).",
      "No: cada OBB se vacía tras extraerlo (libera ~800 MB).",
      "No: el juego inicia directamente; mantén L o R al iniciar para venir aquí."}},

    {"pl", "Ustawienia", "Uruchom grę", "Wyjdź", "Wł.", "Wył.",
     "Góra/Dół: wybór    Lewo/Prawo lub A: zmiana    +: start",
     "Zmiany zostaną zapisane w config.ini przy starcie gry.", "Auto", "Stock",
     "Port (A upuść, B skok)", "Gra (A skok, B upuść)",
     {"Język", "Rozdzielczość", "Wideo wprowadzające", "Przyciski w walce", "Mapa: tempo ZL+ZR",
      "Odwróć oś Y prawej gałki", "Ekran dotykowy", "Taktowanie CPU", "Taktowanie GPU", "Taktowanie RAM", 
      "CPU boost przy wczytywaniu", "FPS w Status Monitor", "Zachowaj pliki OBB", "Ten ekran przy starcie"},
     {"Język gry i tego ekranu.",
      "720, 1080 lub Auto: 1080 w stacji przy starcie, 720 w trybie przenośnym.",
      "Intro NVIDIA przy starcie (+, A lub B je pomija).",
      "Port: A upuść, B skok, X użyj, Y kopnij. Gra: A skok, B upuść.",
      "Na mapie świata przytrzymanie ZL + ZR przyspiesza czas tyle razy.",
      "Kamera góra/dół odwrócona.",
      "Dotyk w trybie przenośnym (niektóre ekrany go wymagają: brak kursora).",
      "Stock to 1020 MHz konsoli; port jest do tego przygotowany.",
      "Stock to taktowanie konsoli (307 MHz w trybie przenośnym).",
      "Stock to taktowanie konsoli (1331 MHz przenośnie, 1600 w stacji).",
      "1785 MHz tylko w długich klatkach (wczytywanie, zapis).",
      "Wysyłaj liczbę klatek do SaltyNX (licznik FPS w Status Monitor).",
      "Wył.: każdy OBB jest opróżniany po rozpakowaniu (zwalnia ~800 MB).",
      "Wył.: gra startuje od razu; przytrzymaj L lub R przy starcie, by tu wrócić."}},

    {"cz", "Nastavení", "Spustit hru", "Ukončit", "Zap.", "Vyp.",
     "Nahoru/Dolů: výběr    Vlevo/Vpravo nebo A: změnit    +: spustit",
     "Změny se uloží do config.ini při spuštění hry.", "Auto", "Stock",
     "Port (A odhodit, B skok)", "Hra (A skok, B odhodit)",
     {"Jazyk", "Rozlišení", "Úvodní video", "Tlačítka v boji", "Mapa: rychlost ZL+ZR",
      "Obrátit osu Y pravé páčky", "Dotyková obrazovka", "Takt CPU", "Takt GPU", "Takt RAM", 
      "Zrychlení CPU při načítání", "FPS pro Status Monitor", "Ponechat soubory OBB",
      "Tato obrazovka při spuštění"},
     {"Jazyk hry a této obrazovky.",
      "720, 1080 nebo Auto: 1080 v doku při spuštění, 720 v ručním režimu.",
      "Úvod NVIDIA při spuštění (+, A nebo B jej přeskočí).",
      "Port: A odhodit, B skok, X použít, Y kop. Hra: A skok, B odhodit.",
      "Na mapě světa podržení ZL + ZR zrychlí čas tolikrát.",
      "Kamera nahoru/dolů obráceně.",
      "Dotyk v ručním režimu (některé obrazovky jej potřebují: není kurzor).",
      "Stock je 1020 MHz konzole; port je pro něj dělaný.",
      "Stock je takt konzole (307 MHz v ručním režimu).",
      "Stock je takt konzole (1331 MHz v ručním režimu, 1600 v doku).",
      "1785 MHz jen v dlouhých snímcích (načítání, ukládání).",
      "Hlásit snímkovou frekvenci do SaltyNX (počítadlo FPS Status Monitoru).",
      "Vyp.: každý OBB se po rozbalení vyprázdní (uvolní ~800 MB).",
      "Vyp.: hra se spustí hned; sem se dostanete podržením L nebo R."}},

    {"hu", "Beállítások", "Játék indítása", "Kilépés", "Be", "Ki",
     "Fel/Le: választás    Balra/Jobbra vagy A: módosítás    +: indítás",
     "A változások a játék indításakor a config.ini-be kerülnek.", "Auto", "Stock",
     "Port (A eldob, B ugrás)", "Játék (A ugrás, B eldob)",
     {"Nyelv", "Felbontás", "Bevezető videó", "Harci gombok", "Térkép: ZL+ZR sebesség",
      "Jobb kar Y fordítva", "Érintőképernyő", "CPU órajel", "GPU órajel", "RAM órajel", "CPU gyorsítás betöltéskor",
      "Status Monitor FPS", "OBB fájlok megtartása", "Ez a képernyő indításkor"},
     {"A játék és ennek a képernyőnek a nyelve.",
      "720, 1080 vagy Auto: dokkolva indításkor 1080, kézi módban 720.",
      "Az NVIDIA bevezető indításkor (+, A vagy B átugorja).",
      "Port: A eldob, B ugrás, X használ, Y rúgás. Játék: A ugrás, B eldob.",
      "A világtérképen a nyomva tartott ZL + ZR ennyiszer gyorsítja az időt.",
      "Kamera fel/le fordítva.",
      "Érintés kézi módban (néhány képernyőhöz kell: nincs kurzor).",
      "A Stock a konzol 1020 MHz-e; a port erre készült.",
      "A Stock a konzolé (kézi módban 307 MHz).",
      "A Stock a konzolé (kézi módban 1331 MHz, dokkolva 1600).",
      "1785 MHz csak a hosszú képkockákban (betöltés, mentés).",
      "Képkockasebesség küldése a SaltyNX-nek (Status Monitor FPS-számláló).",
      "Ki: minden OBB kicsomagolás után kiürül (~800 MB szabadul fel).",
      "Ki: a játék azonnal indul; ide L vagy R nyomva tartásával jutsz."}},

    {"tr", "Ayarlar", "Oyunu başlat", "Çıkış", "Açık", "Kapalı",
     "Yukarı/Aşağı: seç    Sol/Sağ ya da A: değiştir    +: başlat",
     "Değişiklikler oyun başlarken config.ini'ye yazılır.", "Otomatik", "Stock",
     "Port (A bırak, B zıpla)", "Oyun (A zıpla, B bırak)",
     {"Dil", "Çözünürlük", "Açılış videosu", "Savaş tuşları", "Harita: ZL+ZR hızı", "Sağ analog Y ters",
      "Dokunmatik ekran", "CPU hızı", "GPU hızı", "RAM hızı", "Yüklemede CPU takviyesi", "Status Monitor FPS",
      "OBB dosyalarını tut", "Başlangıçta bu ekran"},
     {"Oyunun ve bu ekranın dili.",
      "720, 1080 ya da Otomatik: başlarken dock'taysa 1080, elde 720.",
      "Başlangıçtaki NVIDIA videosu (+, A ya da B geçer).",
      "Port: A bırak, B zıpla, X kullan, Y tekme. Oyun: A zıpla, B bırak, X tekme.",
      "Dünya haritasında ZL + ZR basılıyken zaman bu kadar kat hızlı akar.",
      "Kameranın yukarı/aşağı yönü ters.",
      "Elde dokunmatik (bazı ekranlar ister: imleç yok).",
      "Stock konsolun 1020 MHz'i; port buna göre yapıldı.",
      "Stock konsolunki (elde 307 MHz).",
      "Stock konsolunki (elde 1331 MHz, dock'ta 1600).",
      "Sadece uzun karelerde 1785 MHz (yükleme, kayıt).",
      "Kare hızını SaltyNX'e bildir (Status Monitor FPS sayacı).",
      "Kapalı: her OBB çıkarıldıktan sonra boşaltılır (~800 MB yer açar).",
      "Kapalı: oyun hemen açılır; açılırken L ya da R basılı tutarsan buraya gelir."}},
};

static const Ui *ui(void) {
  const char *l = rt_config_get("game", "language");
  size_t n = strlen(l);
  for (unsigned i = 0; n && i < sizeof k_ui / sizeof k_ui[0]; i++) {
    const char *c = k_ui[i].code;
    for (const char *p = c; (p = strstr(p, l)) != NULL; p++)
      if ((p == c || p[-1] == ',') && (p[n] == ',' || !p[n]))
        return &k_ui[i];
  }
  return &k_ui[0];
}

/* ------------------------------------------------- UTF-8 to code page 437 */
typedef struct {
  unsigned cp;
  unsigned char out; /* a CP437 byte, or an ASCII letter for one it lacks */
} Map;

static const Map k_cp437[] = {
    {0xC7, 0x80}, {0xFC, 0x81}, {0xE9, 0x82}, {0xE2, 0x83}, {0xE4, 0x84}, {0xE0, 0x85}, {0xE5, 0x86},
    {0xE7, 0x87}, {0xEA, 0x88}, {0xEB, 0x89}, {0xE8, 0x8A}, {0xEF, 0x8B}, {0xEE, 0x8C}, {0xEC, 0x8D},
    {0xC4, 0x8E}, {0xC5, 0x8F}, {0xC9, 0x90}, {0xE6, 0x91}, {0xC6, 0x92}, {0xF4, 0x93}, {0xF6, 0x94},
    {0xF2, 0x95}, {0xFB, 0x96}, {0xF9, 0x97}, {0xFF, 0x98}, {0xD6, 0x99}, {0xDC, 0x9A}, {0xE1, 0xA0},
    {0xED, 0xA1}, {0xF3, 0xA2}, {0xFA, 0xA3}, {0xF1, 0xA4}, {0xD1, 0xA5}, {0xBF, 0xA8}, {0xA1, 0xAD},
    {0xDF, 0xE1},
    /* without their marks */
    {0x11F, 'g'}, {0x11E, 'G'}, {0x131, 'i'}, {0x130, 'I'}, {0x15F, 's'}, {0x15E, 'S'}, {0x142, 'l'},
    {0x141, 'L'}, {0x15B, 's'}, {0x15A, 'S'}, {0x17A, 'z'}, {0x179, 'Z'}, {0x17C, 'z'}, {0x17B, 'Z'},
    {0x105, 'a'}, {0x104, 'A'}, {0x119, 'e'}, {0x118, 'E'}, {0x107, 'c'}, {0x106, 'C'}, {0x144, 'n'},
    {0x143, 'N'}, {0x159, 'r'}, {0x158, 'R'}, {0x10D, 'c'}, {0x10C, 'C'}, {0x161, 's'}, {0x160, 'S'},
    {0x17E, 'z'}, {0x17D, 'Z'}, {0x11B, 'e'}, {0x11A, 'E'}, {0x16F, 'u'}, {0x16E, 'U'}, {0x10F, 'd'},
    {0x10E, 'D'}, {0x165, 't'}, {0x164, 'T'}, {0x148, 'n'}, {0x147, 'N'}, {0xFD, 'y'}, {0xDD, 'Y'},
    {0x151, 0x94}, {0x150, 0x99}, {0x171, 0x81}, {0x170, 0x9A}, {0xC1, 'A'}, {0xCD, 'I'}, {0xD3, 'O'},
    {0xDA, 'U'}, {0xC8, 'E'}, {0xC0, 'A'}, {0xD4, 'O'}, {0xCE, 'I'}, {0xC2, 'A'}, {0x153, 'o'},
};

/* s (UTF-8) as console bytes into out; the characters it takes up. */
static int to_console(const char *s, char *out, size_t cap) {
  size_t o = 0;
  int n = 0;
  const unsigned char *p = (const unsigned char *)s;
  while (*p && o + 1 < cap) {
    unsigned cp = *p++;
    if (cp >= 0xC0) {
      int more = cp >= 0xF0 ? 3 : cp >= 0xE0 ? 2 : 1;
      cp &= 0x3Fu >> more;
      while (more-- && (*p & 0xC0) == 0x80)
        cp = (cp << 6) | (*p++ & 0x3Fu);
    }
    unsigned char c = '?';
    if (cp < 0x80) {
      c = (unsigned char)cp;
    } else {
      for (unsigned i = 0; i < sizeof k_cp437 / sizeof k_cp437[0]; i++)
        if (k_cp437[i].cp == cp) {
          c = k_cp437[i].out;
          break;
        }
    }
    out[o++] = (char)c;
    n++;
  }
  out[o] = 0;
  return n;
}

#define COLS 80

static void at(int row, int col) { printf("\x1b[%d;%dH", row, col); }

/* s, padded with spaces to width characters (0: as it is) */
static void put(const char *s, int width) {
  char b[256];
  int n = to_console(s, b, sizeof b);
  fputs(b, stdout);
  for (; n < width; n++)
    putchar(' ');
}

static void centred(int row, const char *s, const char *color) {
  char b[256];
  int n = to_console(s, b, sizeof b);
  at(row, n < COLS ? (COLS - n) / 2 + 1 : 1);
  printf("%s%s\x1b[0m", color, b);
}

/* ------------------------------------------------------------ the values */
static int nfields(const char *s) {
  if (!s || !*s)
    return 0;
  int n = 1;
  for (; *s; s++)
    n += *s == ',';
  return n;
}

static void field(const char *s, int i, char *out, size_t cap) {
  out[0] = 0;
  for (; s && i > 0; i--) {
    s = strchr(s, ',');
    if (s)
      s++;
  }
  if (!s)
    return;
  const char *e = strchr(s, ',');
  size_t len = e ? (size_t)(e - s) : strlen(s);
  if (len >= cap)
    len = cap - 1;
  memcpy(out, s, len);
  out[len] = 0;
}

static int choice_index(const Row *r) {
  const char *ch = rt_config_choices(r->section, r->key), *v = rt_config_get(r->section, r->key);
  char f[32];
  for (int i = 0, n = nfields(ch); i < n; i++) {
    field(ch, i, f, sizeof f);
    if (!strcasecmp(f, v))
      return i;
  }
  return 0;
}

static void value_text(const Row *r, const Ui *u, char *out, size_t cap) {
  const char *v = rt_config_get(r->section, r->key);
  switch (r->kind) {
  case K_BOOL:
    snprintf(out, cap, "%s", rt_config_bool(r->section, r->key) ? u->on : u->off);
    return;
  case K_LANG:
    for (unsigned i = 0; i < sizeof k_lang_names / sizeof k_lang_names[0]; i++)
      if (!strcmp(v, k_lang_names[i][0])) {
        snprintf(out, cap, "%s", k_lang_names[i][1]);
        return;
      }
    break;
  case K_RES:
    if (!strcmp(v, "auto"))
      snprintf(out, cap, "%s", u->autos);
    else
      snprintf(out, cap, "%sp", v);
    return;
  case K_BUTTONS:
    snprintf(out, cap, "%s", !strcmp(v, "game") ? u->game : u->port);
    return;
  case K_FF:
    if (!strcmp(v, "off"))
      snprintf(out, cap, "%s", u->off);
    else
      snprintf(out, cap, "x%s", v);
    return;
  case K_MHZ:
    if (!strcmp(v, "stock"))
      snprintf(out, cap, "%s", u->stock);
    else
      snprintf(out, cap, "%s MHz", v);
    return;
  }
  snprintf(out, cap, "%s", v);
}

static int g_changed;

static void step(const Row *r, int dir) {
  if (r->kind == K_BOOL) {
    rt_config_set(r->section, r->key, rt_config_bool(r->section, r->key) ? "false" : "true");
  } else {
    const char *ch = rt_config_choices(r->section, r->key);
    int n = nfields(ch);
    if (n <= 0)
      return;
    char f[32];
    field(ch, (choice_index(r) + dir + n) % n, f, sizeof f);
    rt_config_set(r->section, r->key, f);
  }
  g_changed = 1;
}

/* ------------------------------------------------------------------ draw */
/* rows: 0 start, 1..NITEMS the options, NITEMS + 1 quit */
#define ROW_START 0
#define ROW_QUIT (NITEMS + 1)

static void draw_console(int sel) {
  const Ui *u = ui();
  printf("\x1b[2J");
  centred(3, PORT_TITLE, "\x1b[32;1m");
  centred(5, u->title, "\x1b[37;1m");

  int row = 8;
  at(row, 8);
  printf("%s  ", sel == ROW_START ? "\x1b[30;42m" : "\x1b[32;1m");
  put(u->start, 0);
  printf("  \x1b[0m");
  row += 2;
  for (int i = 0; i < NITEMS; i++, row++) {
    char v[64];
    value_text(&k_rows[i], u, v, sizeof v);
    at(row, 8);
    printf("%s ", sel == i + 1 ? "\x1b[30;47m" : "");
    put(u->label[i], 34);
    put(v, 29);
    printf("\x1b[0m");
  }
  row++;
  at(row, 8);
  printf("%s  ", sel == ROW_QUIT ? "\x1b[30;41m" : "\x1b[31;1m");
  put(u->quit, 0);
  printf("  \x1b[0m");

  if (sel >= 1 && sel <= NITEMS)
    centred(row + 3, u->help[sel - 1], "\x1b[33m");
  centred(42, u->footer, "\x1b[36m");
  if (g_changed)
    centred(43, u->note, "\x1b[37m");
  fflush(stdout);
  consoleUpdate(NULL);
}

/* ------------------------------------------------- the picture (graphics) */
/* The screen as the game's main menu looks: its painting behind, the
 * parchment panel with the logo. Nothing of the game's art is in the port:
 *   1. <game folder>/launcher/background.jpg (or .png) and logo.png, the
 *      player's own pictures;
 *   2. else the game's own textures from the extracted OBBs (the .dds whose
 *      name says what it is; the log lists what was found);
 *   3. else a green wash with the title in letters. */
static int g_gfx; /* 1: mg_init done, the picture is drawn */

static int load_picture(const char *path, MgImage *out) {
  if (rt_file_size(path) <= 0)
    return -1;
  int w, h;
  unsigned char *px = wb_image_load(path, &w, &h);
  if (!px)
    return -1;
  out->px = (uint32_t *)px; /* R,G,B,A bytes: 0xAABBGGRR */
  out->w = w;
  out->h = h;
  debugPrintf("[menu] %s: %dx%d\n", path, w, h);
  return 0;
}

static int own_picture(const char *const *names, MgImage *out) {
  char p[512];
  for (; *names; names++) {
    rt_root_path(p, sizeof p, *names);
    if (load_picture(p, out) == 0)
      return 0;
  }
  return -1;
}

static int has(const char *s, const char *w) { /* w in s, case aside */
  for (size_t n = strlen(w); *s; s++)
    if (!strncasecmp(s, w, n))
      return 1;
  return 0;
}

/* the score of a texture's name for what is looked for: 0 not it */
static int score_name(const char *n, int logo) {
  if (!has(n, ".dds"))
    return 0;
  if (logo) {
    if (has(n, "warrider") || has(n, "taleworlds") || has(n, "_mp") ||
        has(n, "multiplayer") || has(n, "banner"))
      return 0;
    if (has(n, "warband_logo"))
      return 50;
    if (has(n, "game_logo"))
      return 40;
    if (has(n, "mb_logo"))
      return 30;
    if (has(n, "logo"))
      return 10;
    return 0;
  }
  if (has(n, "main_menu_nord"))
    return 50;
  if (has(n, "main_menu_background") || has(n, "main_menu_bg"))
    return 40;
  if (has(n, "nord") && has(n, "menu"))
    return 30;
  if (has(n, "main_menu"))
    return 10;
  return 0;
}

static int obb_picture(int logo, MgImage *out) {
  static const char *const dirs[] = {"obb/patch/Modules/Native/Textures", "obb/patch/Textures",
                                     "obb/main/Modules/Native/Textures", "obb/main/Textures", NULL};
  char best[512] = "", p[512];
  int best_score = 0;
  long best_size = 0;
  for (int d = 0; dirs[d]; d++) {
    char dir[384];
    rt_root_path(dir, sizeof dir, dirs[d]);
    DIR *dp = opendir(dir);
    if (!dp)
      continue;
    struct dirent *e;
    while ((e = readdir(dp)) != NULL) {
      int sc = score_name(e->d_name, logo);
      if (!sc)
        continue;
      snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
      long sz = rt_file_size(p);
      debugPrintf("[menu] %s candidate: %s (%ld bytes, score %d)\n", logo ? "logo" : "background", p, sz, sc);
      if (sz > 0 && (sc > best_score || (sc == best_score && sz > best_size))) {
        best_score = sc;
        best_size = sz;
        snprintf(best, sizeof best, "%s", p);
      }
    }
    closedir(dp);
  }
  if (!best_score)
    return -1;
  char what[160];
  int r = mg_load_dds(best, out, what, sizeof what);
  debugPrintf("[menu] %s: %s %s\n", logo ? "logo" : "background", best, what);
  return r;
}

static void gfx_init(void) {
  static const char *const own_bg[] = {"launcher/background.jpg", "launcher/background.jpeg",
                                       "launcher/background.png", NULL};
  static const char *const own_logo[] = {"launcher/logo.png", NULL};
  MgImage bg = {0}, logo = {0};
  int has_bg = own_picture(own_bg, &bg) == 0, bg_stbi = has_bg;
  if (!has_bg)
    has_bg = obb_picture(0, &bg) == 0;
  int has_logo = own_picture(own_logo, &logo) == 0, logo_stbi = has_logo;
  if (!has_logo)
    has_logo = obb_picture(1, &logo) == 0;
  g_gfx = mg_init(has_bg ? &bg : NULL, has_logo ? &logo : NULL, PORT_TITLE, "v" WB_PORT_VERSION) == 0;
  if (bg_stbi)
    wb_image_free(bg.px);
  else if (has_bg)
    mg_free(&bg);
  if (logo_stbi)
    wb_image_free(logo.px);
  else if (has_logo)
    mg_free(&logo);
  debugPrintf("[menu] picture: background %s, logo %s%s\n", has_bg ? "yes" : "no", has_logo ? "yes" : "no",
              g_gfx ? "" : " (no memory: the text screen)");
}

/* The console's own renderer (libnx console_sw.c): its framebuffer, which
 * the picture goes into whole, in place of the console's letters. */
struct ConsoleSw {
  ConsoleRenderer base;
  Framebuffer fb;
  u16 *frameBuffer;
  u32 frameBufferStride;
  bool initialized;
};
ConsoleRenderer *getDefaultConsoleRenderer(void);

static int present(void) {
  struct ConsoleSw *sw = (struct ConsoleSw *)getDefaultConsoleRenderer();
  if (!log_console_active() || !sw || !sw->initialized)
    return -1;
  if (sw->frameBuffer) /* a frame of letters begun: out with it first */
    consoleUpdate(NULL);
  u32 stride = 0;
  u16 *fb = framebufferBegin(&sw->fb, &stride);
  if (!fb)
    return -1;
  mg_to_565(fb, (int)(stride / sizeof(u16)));
  framebufferEnd(&sw->fb);
  return 0;
}

static void draw(int sel) {
  if (!g_gfx) {
    draw_console(sel);
    return;
  }
  const Ui *u = ui();
  static char values[NITEMS][64];
  MgRow rows[NITEMS + 2];
  rows[0] = (MgRow){u->start, NULL, 1};
  for (int i = 0; i < NITEMS; i++) {
    value_text(&k_rows[i], u, values[i], sizeof values[i]);
    rows[i + 1] = (MgRow){u->label[i], values[i], 0};
  }
  rows[ROW_QUIT] = (MgRow){u->quit, NULL, 2};
  MgView v = {rows, NITEMS + 2, sel, sel >= 1 && sel <= NITEMS ? u->help[sel - 1] : NULL, u->footer,
              g_changed ? u->note : NULL};
  mg_draw(&v);
  if (present() != 0) { /* the framebuffer is not ours to draw on: letters */
    g_gfx = 0;
    mg_shutdown();
    draw_console(sel);
  }
}

/* ------------------------------------------------------------------ run */
/* 1: the player chose to quit. */
int wb_menu_run(void) {
  if (!log_console_active())
    return 0;
  rt_pad_setup(1, 1);
  PadState pad;
  padInitializeDefault(&pad);
  padUpdate(&pad);
  svcSleepThread(30000000LL);
  padUpdate(&pad);
  u64 held0 = padGetButtons(&pad);
  int forced = (held0 & (HidNpadButton_L | HidNpadButton_R)) != 0;
  if (!rt_config_bool("launcher", "show_menu") && !forced)
    return 0;
  debugPrintf("[menu] settings screen%s\n", forced ? " (L/R held)" : "");

  gfx_init();
  int sel = ROW_START, quit = 0, dirty = 1;
  u64 repeat_at = 0;
  const u64 move = HidNpadButton_AnyUp | HidNpadButton_AnyDown;
  u64 ignore = held0; /* buttons held as the screen comes up: nothing until let go */
  for (;;) {
    if (rt_exit_requested() || !appletMainLoop()) {
      quit = 1;
      break;
    }
    rt_applet_poll();
    if (!rt_focused()) {
      svcSleepThread(50000000LL);
      dirty = 1;
      continue;
    }
    padUpdate(&pad);
    u64 held = padGetButtons(&pad);
    ignore &= held;
    u64 down = padGetButtonsDown(&pad) & ~ignore;
    u64 now = armTicksToNs(armGetSystemTick()) / 1000000ull;
    if (held & move & ~ignore) { /* up / down repeat while held */
      if (down & move)
        repeat_at = now + 400;
      else if (now >= repeat_at) {
        down |= held & move;
        repeat_at = now + 90;
      }
    }
    if (down & HidNpadButton_AnyUp) {
      sel = sel == 0 ? ROW_QUIT : sel - 1;
      dirty = 1;
    }
    if (down & HidNpadButton_AnyDown) {
      sel = sel == ROW_QUIT ? 0 : sel + 1;
      dirty = 1;
    }
    if (sel >= 1 && sel <= NITEMS) {
      if (down & (HidNpadButton_AnyRight | HidNpadButton_A)) {
        step(&k_rows[sel - 1], 1);
        dirty = 1;
      } else if (down & HidNpadButton_AnyLeft) {
        step(&k_rows[sel - 1], -1);
        dirty = 1;
      }
    }
    if ((down & HidNpadButton_Plus) || (sel == ROW_START && (down & HidNpadButton_A)))
      break;
    if (sel == ROW_QUIT && (down & HidNpadButton_A)) {
      quit = 1;
      break;
    }
    if (dirty) {
      draw(sel);
      dirty = 0;
    }
    svcSleepThread(16000000LL);
  }

  if (g_changed) {
    int r = rt_config_save();
    debugPrintf("[menu] config.ini %s\n", r == 0 ? "saved" : "NOT saved");
    wb_clock_reconfigure();
  }
  if (g_gfx) {
    mg_shutdown();
    g_gfx = 0;
  }
  printf("\x1b[2J");
  fflush(stdout);
  consoleUpdate(NULL);
  debugPrintf("[menu] %s\n", quit ? "quit" : "start");
  return quit;
}
