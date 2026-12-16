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

    tools/make_gamepad_layout.py      -> assets/gamepad/gamepad_layout_{port,game}.dds

Needs Pillow (DXT5 writing: 11.2 or later). MIT.
"""
import os
import sys

from PIL import Image, ImageDraw, ImageFont

TOP = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FONT = os.path.join(TOP, "fonts", "EBGaramond12-Regular-subset.otf")
OUT_DIR = os.path.join(TOP, "assets", "gamepad")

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

LAYOUTS = {
    # face button -> label; the port's swaps the four so a weapon is not dropped by mistake
    "port": {"X": "Talk / Use", "A": "Drop Weapon", "B": "Jump", "Y": "Kick"},
    "game": {"X": "Kick", "A": "Jump", "B": "Drop Weapon", "Y": "Talk / Use"},
}
NOTES = {
    "port": "A B X Y: the port's battle layout (the settings screen changes it)",
    "game": "A B X Y: the game's own battle layout",
}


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


def text(d, xy, t, size, fill=INK, anchor="ls"):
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


def labels(d, layout):
    LX, RX = 96, 416  # the label columns' inner edges
    # --- above: the shoulders, - and +
    text(d, (LX + 12, 112), "Leave", 15, anchor="rs")
    leader(d, [(LX + 16, 108), (150, 108), (MINUS[0], MINUS[1] - 6)])
    text(d, (LX, 138), "Next Shield", 15, anchor="rs")
    badge(d, (LX + 14, 133), "L")
    leader(d, [(LX + 24, 133), (128, 133), (142, L_BAR[1] + 1)])
    text(d, (LX, 164), "Defend", 15, anchor="rs")
    badge(d, (LX + 14, 159), "ZL")
    leader(d, [(LX + 24, 159), (124, 159), (136, ZL_BAR[1] + 1)])

    text(d, (RX - 12, 112), "Start", 15, anchor="ls")
    leader(d, [(RX - 16, 108), (362, 108), (PLUS[0], PLUS[1] - 6)])
    text(d, (RX, 138), "Next Weapon", 15, anchor="ls")
    badge(d, (RX - 14, 133), "R")
    leader(d, [(RX - 24, 133), (384, 133), (370, R_BAR[1] + 1)])
    text(d, (RX, 164), "Attack", 15, anchor="ls")
    badge(d, (RX - 14, 159), "ZR")
    leader(d, [(RX - 24, 159), (388, 159), (376, ZR_BAR[1] + 1)])

    # --- left: the stick, then the d-pad (its four buttons)
    text(d, (LX, 236), "Movement", 15, anchor="rs")
    text(d, (LX, 252), "Click: FPS Mode", 12, anchor="rs")
    leader(d, [(LX + 4, 240), (STICK_L[0] - 21, 240)])
    up, left, down, right = ((DPAD[0], DPAD[1] - 12), (DPAD[0] - 12, DPAD[1]),
                             (DPAD[0], DPAD[1] + 12), (DPAD[0] + 12, DPAD[1]))
    text(d, (LX, 294), "Quests", 15, anchor="rs")
    leader(d, [(LX + 4, 290), (up[0] - 7, 290), (up[0] - 6, up[1])])
    text(d, (LX, 310), "Select Troops", 15, anchor="rs")
    leader(d, [(LX + 4, 306), (left[0] - 9, 306), (left[0] - 7, left[1])])
    text(d, (LX, 326), "Weapon Mode", 15, anchor="rs")
    leader(d, [(LX + 4, 322), (down[0] - 7, 322), (down[0] - 6, down[1])])
    text(d, (LX, 342), "Orders", 15, anchor="rs")
    leader(d, [(LX + 4, 338), (right[0] + 9, 338), (right[0] + 7, right[1] + 3)])

    # --- right: the face buttons (badges: their letters on the drawing), then the stick
    y = 228
    for k in ("X", "Y", "B", "A"):
        badge(d, (RX - 2, y - 4), k)
        text(d, (RX + 10, y + 1), layout[k], 14, anchor="ls")
        y += 21
    text(d, (RX, 316), "Look", 15, anchor="ls")
    text(d, (RX, 332), "Click: Zoom", 12, anchor="ls")
    leader(d, [(RX - 4, 312), (STICK_R[0] + 21, 312)])


def make(name):
    img = Image.new("RGBA", (512 * S, 512 * S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    console(d)
    labels(d, LAYOUTS[name])
    text(d, (256, 400), NOTES[name], 12, (60, 40, 20, 235), "ms")
    return img.resize((OUT, OUT), Image.LANCZOS)


def main():
    os.makedirs(OUT_DIR, exist_ok=True)
    for name in LAYOUTS:
        img = make(name)
        path = os.path.join(OUT_DIR, f"gamepad_layout_{name}.dds")
        img.save(path, pixel_format="DXT5")
        if "--preview" in sys.argv:
            bg = Image.new("RGBA", img.size, (214, 196, 160, 255))
            bg.alpha_composite(img)
            bg.convert("RGB").save(f"/tmp/gamepad_layout_{name}.png")
        print(path)


if __name__ == "__main__":
    main()
