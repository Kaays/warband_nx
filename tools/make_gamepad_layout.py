#!/usr/bin/env python3
"""The controls picture of the game's Options > Controls tab, for a Switch Lite.

The game shows Textures/gamepad_layout.dds there: an NVIDIA Shield controller
with what each button does, drawn on a transparent ground (the parchment is the
game's window). This draws our own in its place -- a Switch Lite, with the
Shield's labels moved to the Switch's buttons -- in two versions, one for each
battle-button layout (the port's and the game's). wb_gamepad.c gives the game
the one that matches [controls] button_layout.

Nothing of the game's picture is used: the drawing is made here, in the same
manner (a translucent dark body, red leader lines, dark labels). The font is EB
Garamond (fonts/, SIL OFL). Coordinates are in the game picture's 512 x 512
space; it is drawn 4 times larger and made smaller for smooth edges.

In every language of the port (en, de, fr, es, pl, cz, hu, tr; engb uses en),
for both layouts: 16 pictures, DXT5 1024 x 1024, kept zlib-compressed (they are
mostly transparent: about 70 KB each instead of 1 MB).

    tools/make_gamepad_layout.py [--preview]
        -> assets/gamepad/gamepad_<lang>_<layout>.dds.z
        -> source/wb_gamepad_art.S (the table that builds them in)

Needs Pillow (DXT5 writing: 11.2 or later). MIT.
"""
import io
import os
import sys
import zlib

from PIL import Image, ImageDraw, ImageFont

TOP = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FONT = os.path.join(TOP, "fonts", "EBGaramond12-Regular-subset.otf")
OUT_DIR = os.path.join(TOP, "assets", "gamepad")
ART_S = os.path.join(TOP, "source", "wb_gamepad_art.S")

S = 4  # drawing scale over the 512 space
OUT = 1024  # the texture's size (the game stretches it over its frame)

BODY = (35, 26, 16, 104)  # the game's own: dark brown, see-through
BODY_EDGE = (20, 14, 8, 215)
PART = (28, 20, 12, 175)  # sticks, buttons, screen
PART_EDGE = (12, 8, 4, 230)
GLYPH = (226, 214, 190, 255)  # letters on the buttons
INK = (16, 10, 4, 245)  # labels
LINE = (196, 0, 0, 255)
LINE_EDGE = (40, 0, 0, 255)
BADGE = (88, 62, 50, 255)
BADGE_INK = (240, 230, 214, 255)

# The labels, after the Shield picture's; the port's layout swaps the four face
# buttons (A drop, B jump, X use, Y kick) so a weapon is not dropped by mistake.
KEYS = ("leave", "next_shield", "defend", "start", "next_weapon", "attack", "movement", "click_fps",
        "quests", "select_troops", "weapon_mode", "orders", "use", "kick", "jump", "drop", "look", "click_zoom",
        "note_port", "note_game")
TEXT = {
    "en": ("Leave", "Next Shield", "Defend", "Start", "Next Weapon", "Attack", "Movement", "Click: FPS Mode",
           "Quests", "Select Troops", "Weapon Mode", "Orders", "Talk / Use", "Kick", "Jump", "Drop Weapon", "Look",
           "Click: Zoom", "A B X Y: the port's battle layout (the settings screen changes it)",
           "A B X Y: the game's own battle layout"),
    "de": ("Verlassen", "Nächster Schild", "Blocken", "Start", "Nächste Waffe", "Angriff", "Bewegung",
           "Drücken: Ego-Ansicht", "Aufträge", "Truppen wählen", "Waffenmodus", "Befehle", "Reden / Benutzen",
           "Treten", "Springen", "Waffe ablegen", "Umsehen", "Drücken: Zoom",
           "A B X Y: Kampfbelegung des Ports (im Einstellungsbildschirm änderbar)",
           "A B X Y: die Kampfbelegung des Spiels"),
    "fr": ("Quitter", "Bouclier suivant", "Défendre", "Start", "Arme suivante", "Attaquer", "Déplacement",
           "Appui : vue subjective", "Quêtes", "Choisir les troupes", "Mode d'arme", "Ordres", "Parler / Utiliser",
           "Coup de pied", "Sauter", "Lâcher l'arme", "Regarder", "Appui : zoom",
           "A B X Y : disposition du portage en bataille (modifiable à l'écran des paramètres)",
           "A B X Y : disposition d'origine du jeu en bataille"),
    "es": ("Salir", "Siguiente escudo", "Defender", "Start", "Siguiente arma", "Atacar", "Movimiento",
           "Pulsar: modo FPS", "Misiones", "Elegir tropas", "Modo de arma", "Órdenes", "Hablar / Usar", "Patada",
           "Saltar", "Soltar arma", "Mirar", "Pulsar: zoom",
           "A B X Y: disposición del port en batalla (se cambia en la pantalla de ajustes)",
           "A B X Y: disposición original del juego en batalla"),
    "pl": ("Wyjdź", "Następna tarcza", "Obrona", "Start", "Następna broń", "Atak", "Ruch", "Wciśnij: widok FPP",
           "Zadania", "Wybór oddziałów", "Tryb broni", "Rozkazy", "Rozmowa / Użyj", "Kopnięcie", "Skok",
           "Upuść broń", "Rozglądanie", "Wciśnij: zoom",
           "A B X Y: układ portu w bitwie (zmiana na ekranie ustawień)", "A B X Y: oryginalny układ gry w bitwie"),
    "cz": ("Odejít", "Další štít", "Bránit", "Start", "Další zbraň", "Útok", "Pohyb", "Stisk: pohled FPS", "Úkoly",
           "Výběr jednotek", "Režim zbraně", "Rozkazy", "Mluvit / Použít", "Kop", "Skok", "Odhodit zbraň",
           "Rozhlížení", "Stisk: přiblížení",
           "A B X Y: bojové rozložení portu (změna na obrazovce nastavení)", "A B X Y: původní bojové rozložení hry"),
    "hu": ("Kilépés", "Következő pajzs", "Védekezés", "Start", "Következő fegyver", "Támadás", "Mozgás",
           "Lenyomás: FPS nézet", "Küldetések", "Csapatválasztás", "Fegyvermód", "Parancsok", "Beszéd / Használat",
           "Rúgás", "Ugrás", "Fegyver eldobása", "Nézelődés", "Lenyomás: nagyítás",
           "A B X Y: a port csatakiosztása (a beállítások képernyőn módosítható)",
           "A B X Y: a játék eredeti csatakiosztása"),
    "tr": ("Ayrıl", "Sonraki Kalkan", "Savun", "Start", "Sonraki Silah", "Saldır", "Hareket", "Bas: FPS Modu",
           "Görevler", "Asker Seç", "Silah Modu", "Emirler", "Konuş / Kullan", "Tekme", "Zıpla", "Silahı Bırak",
           "Bakış", "Bas: Yakınlaştır", "A B X Y: portun savaş düzeni (ayarlar ekranından değiştirilir)",
           "A B X Y: oyunun kendi savaş düzeni"),
}
FACE_KEY = {"port": {"X": "use", "A": "drop", "B": "jump", "Y": "kick"},
            "game": {"X": "kick", "A": "jump", "B": "drop", "Y": "use"}}


def s(v):
    return int(round(v * S))


def font(size):
    return ImageFont.truetype(FONT, s(size))


def rrect(d, box, r, fill, edge, w=1.2):
    x0, y0, x1, y1 = box
    d.rounded_rectangle([s(x0), s(y0), s(x1), s(y1)], radius=s(r), fill=fill, outline=edge, width=s(w))


def circle(d, c, r, fill, edge, w=1.2):
    x, y = c
    d.ellipse([s(x - r), s(y - r), s(x + r), s(y + r)], fill=fill, outline=edge, width=s(w))


def text(d, xy, t, size, fill=INK, anchor="ls", room=None):
    """room: the width it has (in the 512 space); a longer text is made smaller to fit."""
    if room:
        while size > 9 and font(size).getlength(t) > s(room):
            size -= 0.5
    d.text((s(xy[0]), s(xy[1])), t, font=font(size), fill=fill, anchor=anchor)


def leader(d, pts):
    """A red leader line with a dark edge, through the points, ending in a dot."""
    sp = [(s(x), s(y)) for x, y in pts]
    d.line(sp, fill=LINE_EDGE, width=s(3.2), joint="curve")
    d.line(sp, fill=LINE, width=s(1.6), joint="curve")
    x, y = pts[-1]
    circle(d, (x, y), 2.0, LINE, LINE_EDGE, 0.8)


def badge(d, c, t):
    circle(d, c, 9, BADGE, (40, 26, 20, 255), 1.0)
    text(d, (c[0], c[1] + 0.5), t, 10.5 if len(t) < 2 else 9, BADGE_INK, "mm")


# ------------------------------------------------------------- the console
BODY_BOX = (100, 196, 412, 366)
STICK_L, STICK_R = (139, 238), (373, 312)
DPAD = (139, 304)
FACE = {"X": (373, 233), "Y": (360, 246), "A": (386, 246), "B": (373, 259)}
MINUS, PLUS = (162, 210), (350, 210)
CAPTURE, HOME = (162, 350), (350, 350)
SCREEN = (180, 212, 332, 350)
L_BAR, ZL_BAR = (112, 189, 170, 196), (120, 183, 162, 190)
R_BAR, ZR_BAR = (342, 189, 400, 196), (350, 183, 392, 190)


def console(d):
    # the shoulder buttons behind the body: ZL / ZR, then L / R
    for box in (ZL_BAR, ZR_BAR):
        rrect(d, box, 3, PART, PART_EDGE, 1.0)
    for box in (L_BAR, R_BAR):
        rrect(d, box, 3, PART, PART_EDGE, 1.0)
    rrect(d, BODY_BOX, 70, BODY, BODY_EDGE, 1.6)
    # a faint inner edge, as the original's moulded look
    x0, y0, x1, y1 = BODY_BOX
    rrect(d, (x0 + 4, y0 + 4, x1 - 4, y1 - 4), 66, None, (90, 70, 46, 90), 0.8)
    # the screen, dark
    rrect(d, SCREEN, 4, (14, 10, 6, 150), PART_EDGE, 1.2)
    # sticks
    for c in (STICK_L, STICK_R):
        circle(d, c, 20, PART, PART_EDGE, 1.4)
        circle(d, c, 13, (44, 33, 22, 200), PART_EDGE, 1.0)
    # the d-pad: four buttons, as the Lite has
    for dx, dy, glyph in ((0, -11, "▲"), (0, 11, "▼"), (-11, 0, "◀"), (11, 0, "▶")):
        circle(d, (DPAD[0] + dx, DPAD[1] + dy), 6, PART, PART_EDGE, 1.0)
        # small triangles drawn, not font glyphs (the font has none)
        cx, cy = DPAD[0] + dx, DPAD[1] + dy
        k = 2.6
        if dy < 0:
            tri = [(cx, cy - k), (cx - k, cy + k * 0.7), (cx + k, cy + k * 0.7)]
        elif dy > 0:
            tri = [(cx, cy + k), (cx - k, cy - k * 0.7), (cx + k, cy - k * 0.7)]
        elif dx < 0:
            tri = [(cx - k, cy), (cx + k * 0.7, cy - k), (cx + k * 0.7, cy + k)]
        else:
            tri = [(cx + k, cy), (cx - k * 0.7, cy - k), (cx - k * 0.7, cy + k)]
        d.polygon([(s(x), s(y)) for x, y in tri], fill=GLYPH)
    # face buttons with their letters
    for k, c in FACE.items():
        circle(d, c, 7, PART, PART_EDGE, 1.0)
        text(d, (c[0], c[1] + 0.4), k, 9, GLYPH, "mm")
    # - and +
    d.rectangle([s(MINUS[0] - 4), s(MINUS[1] - 0.9), s(MINUS[0] + 4), s(MINUS[1] + 0.9)], fill=GLYPH)
    d.rectangle([s(PLUS[0] - 4), s(PLUS[1] - 0.9), s(PLUS[0] + 4), s(PLUS[1] + 0.9)], fill=GLYPH)
    d.rectangle([s(PLUS[0] - 0.9), s(PLUS[1] - 4), s(PLUS[0] + 0.9), s(PLUS[1] + 4)], fill=GLYPH)
    # capture and home, unlabelled (the console's own)
    rrect(d, (CAPTURE[0] - 4, CAPTURE[1] - 4, CAPTURE[0] + 4, CAPTURE[1] + 4), 1.5, PART, PART_EDGE, 0.8)
    circle(d, HOME, 4.5, PART, PART_EDGE, 0.8)


def labels(d, t, layout):
    T = dict(zip(KEYS, t))
    LX, RX = 96, 416  # the label columns' inner edges
    # --- above: the shoulders, - and +
    text(d, (LX + 12, 112), T["leave"], 15, anchor="rs", room=LX + 10)
    leader(d, [(LX + 16, 108), (150, 108), (MINUS[0], MINUS[1] - 6)])
    text(d, (LX, 138), T["next_shield"], 15, anchor="rs", room=LX - 2)
    badge(d, (LX + 14, 133), "L")
    leader(d, [(LX + 24, 133), (128, 133), (142, L_BAR[1] + 1)])
    text(d, (LX, 164), T["defend"], 15, anchor="rs", room=LX - 2)
    badge(d, (LX + 14, 159), "ZL")
    leader(d, [(LX + 24, 159), (124, 159), (136, ZL_BAR[1] + 1)])

    text(d, (RX - 12, 112), T["start"], 15, anchor="ls", room=500 - RX)
    leader(d, [(RX - 16, 108), (362, 108), (PLUS[0], PLUS[1] - 6)])
    text(d, (RX, 138), T["next_weapon"], 15, anchor="ls", room=510 - RX)
    badge(d, (RX - 14, 133), "R")
    leader(d, [(RX - 24, 133), (384, 133), (370, R_BAR[1] + 1)])
    text(d, (RX, 164), T["attack"], 15, anchor="ls", room=510 - RX)
    badge(d, (RX - 14, 159), "ZR")
    leader(d, [(RX - 24, 159), (388, 159), (376, ZR_BAR[1] + 1)])

    # --- left: the stick, then the d-pad (its four buttons)
    text(d, (LX, 236), T["movement"], 15, anchor="rs", room=LX - 2)
    text(d, (LX, 252), T["click_fps"], 12, anchor="rs", room=LX - 2)
    leader(d, [(LX + 4, 240), (STICK_L[0] - 21, 240)])
    up, left, down, right = ((DPAD[0], DPAD[1] - 12), (DPAD[0] - 12, DPAD[1]),
                             (DPAD[0], DPAD[1] + 12), (DPAD[0] + 12, DPAD[1]))
    text(d, (LX, 294), T["quests"], 15, anchor="rs", room=LX - 2)
    leader(d, [(LX + 4, 290), (up[0] - 7, 290), (up[0] - 6, up[1])])
    text(d, (LX, 310), T["select_troops"], 15, anchor="rs", room=LX - 2)
    leader(d, [(LX + 4, 306), (left[0] - 9, 306), (left[0] - 7, left[1])])
    text(d, (LX, 326), T["weapon_mode"], 15, anchor="rs", room=LX - 2)
    leader(d, [(LX + 4, 322), (down[0] - 7, 322), (down[0] - 6, down[1])])
    text(d, (LX, 342), T["orders"], 15, anchor="rs", room=LX - 2)
    leader(d, [(LX + 4, 338), (right[0] + 9, 338), (right[0] + 7, right[1] + 3)])

    # --- right: the face buttons (badges: their letters on the drawing), then the stick
    y = 228
    for k in ("X", "Y", "B", "A"):
        badge(d, (RX - 2, y - 4), k)
        text(d, (RX + 10, y + 1), T[FACE_KEY[layout][k]], 14, anchor="ls", room=510 - RX - 10)
        y += 21
    text(d, (RX, 316), T["look"], 15, anchor="ls", room=510 - RX)
    text(d, (RX, 332), T["click_zoom"], 12, anchor="ls", room=510 - RX)
    leader(d, [(RX - 4, 312), (STICK_R[0] + 21, 312)])


def make(lang, layout):
    img = Image.new("RGBA", (512 * S, 512 * S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    console(d)
    t = TEXT[lang]
    labels(d, t, layout)
    note = dict(zip(KEYS, t))["note_" + layout]
    text(d, (256, 400), note, 12, (60, 40, 20, 235), "ms", room=480)
    return img.resize((OUT, OUT), Image.LANCZOS)


def main():
    os.makedirs(OUT_DIR, exist_ok=True)
    for f in os.listdir(OUT_DIR):
        if f.startswith("gamepad_"):
            os.remove(os.path.join(OUT_DIR, f))
    names = []
    for lang in TEXT:
        for layout in ("port", "game"):
            img = make(lang, layout)
            buf = io.BytesIO()
            img.save(buf, format="DDS", pixel_format="DXT5")
            name = f"{lang}_{layout}"
            with open(os.path.join(OUT_DIR, f"gamepad_{name}.dds.z"), "wb") as f:
                f.write(zlib.compress(buf.getvalue(), 9))
            names.append((name, len(buf.getvalue())))
            if "--preview" in sys.argv:
                bg = Image.new("RGBA", img.size, (214, 196, 160, 255))
                bg.alpha_composite(img)
                bg.convert("RGB").save(f"/tmp/gamepad_{name}.png")
    with open(ART_S, "w") as f:
        f.write("/* wb_gamepad_art.S -- written by tools/make_gamepad_layout.py: the Options >\n"
                " * Controls pictures (wb_gamepad.c), zlib-compressed DXT5 DDS files, and a\n"
                " * table of them: {name, data, size, unpacked size} ..., {0}. Paths from the\n"
                " * repository's top, where the build runs. MIT. */\n"
                "  .section .rodata.wb_gamepad_art, \"a\"\n  .balign 4\n  .global wb_gp_art\nwb_gp_art:\n")
        for n, full in names:
            f.write(f"  .4byte gp_n_{n}, gp_d_{n}, gp_e_{n} - gp_d_{n}, {full}\n")
        f.write("  .4byte 0, 0, 0, 0\n")
        for n, _ in names:
            f.write(f"gp_n_{n}:\n  .asciz \"{n}\"\n")
        for n, _ in names:
            f.write(f"  .balign 4\ngp_d_{n}:\n  .incbin \"assets/gamepad/gamepad_{n}.dds.z\"\ngp_e_{n}:\n")
        f.write("  .section .note.GNU-stack, \"\", %progbits\n")
    print(f"{len(names)} pictures, {ART_S}")


if __name__ == "__main__":
    main()
