# warband_nx — Mount & Blade: Warband for Nintendo Switch

An **unofficial** native Nintendo Switch port of the **32-bit Android (armeabi-v7a) release of Mount & Blade:
Warband 1.071, NVIDIA Tegra build** (`com.taleworlds.mbwarband`), on the
[android32](https://github.com/aks796/android32) runtime. Version 1.0.0: playable at stock clocks,
in English, English UK, German, French, Spanish, Polish, Czech, Hungarian or Turkish.

No game code or assets are included. You need your own copy of the game.

## What you need

- Atmosphère with 32-bit homebrew support, and [sphaira](https://github.com/ITotalJustice/sphaira) for the
  HOME-menu forwarder.
- Your own Warband 1.071 (Tegra) **APK** and its two **OBB** files, copied as they are (not extracted):

```text
sdmc:/switch/warband_nx/
├── warband_nx.nro
├── warband.apk        (any name)
└── obb/
    ├── main.40.com.taleworlds.mbwarband.obb
    └── patch.60.com.taleworlds.mbwarband.obb
```

The first start extracts the OBBs (FAT images) into `obb/main/` and `obb/patch/` with a progress bar. With
`keep_obb_files = false` in `config.ini` the OBB files are emptied afterwards to free about 800 MB.

## Settings screen

Before the game starts, a settings screen, in the chosen language: language, resolution, intro video, battle buttons,
the map's ZL + ZR speed, stick and touch, CPU / GPU / RAM clocks, the loading boost, Status Monitor FPS, keeping
the OBBs. D-pad / left stick to choose, Left / Right or A to change, + to start. The choices go to
`config.ini` (which can still be edited by hand). `show_menu = false` under `[launcher]` skips the screen;
holding L or R while the game starts opens it anyway.

It looks like the game's main menu: the painting behind, a parchment panel with the logo. The port ships none of
the game's art; the pictures come from your own files, in this order:

1. `sdmc:/switch/warband_nx/launcher/background.jpg` (or `.png`) and `launcher/logo.png`, if you put them there
   (any size; the background is scaled to fill 1280 x 720, the logo keeps its transparency);
2. otherwise the game's own textures in the extracted OBBs, when their names say what they are (`debug.log`
   lists what was found, `[menu]` lines);
3. otherwise a green wash with the title in letters.

## Controls

The game's own gamepad support does most of it: menus, the map, battles. In battle the port moves four
buttons so the weapon is not thrown away by accident:

| Button | Port layout (default) | Game layout |
|---|---|---|
| A | drop weapon | jump |
| B | jump | drop weapon |
| X | use / talk | kick |
| Y | kick | use / talk |

ZR attack, ZL block, R / L switch weapon, − map / town menu, D-pad left/right orders, R3 zoom, L3 first
person: the game's own. **ZL + ZR held together on the world map: time runs faster** (like Ctrl+Space on the
PC; `map_fast_forward = 4` in `config.ini`: off, 2, 3, 4, 6 or 8). `button_layout = game` in `config.ini` keeps the game's layout; buttons you rebind
in the game's controls menu stay as you set them.

**Some screens need the touch screen.** The port has no on-screen cursor: a few buttons the gamepad cannot
reach (for example *Next page* on the banner choice at the start) are tapped. Handheld only for those.

With [SaltyNX](https://github.com/masagrator/SaltyNX) installed, Status Monitor's FPS counter works: the port
reports its frames to SaltyNX itself (`saltynx = false` in `config.ini` turns that off).

The intro video plays at start (+, A or B skips it; `intro_video = false` turns it off).

## Build

Linux with git and Docker:

```sh
tools/setup_deps.sh          # once: libnx32, Mesa and FFmpeg (--no-video: without the intro video)
./build.sh                   # -> warband_nx.nsp
./launcher/build.sh          # -> launcher/warband_nx.nro
```

## How it works

- `source/wb_main.c`: loads `libfmodex.so` then `libMBExpMobile.so`, and plays Android's part for a
  NativeActivity (onCreate, the lifecycle, the window, the input queue, HOME/sleep).
- `source/wb_input.c`: the AInputQueue; touch and controllers as Android events (the Shield controller layout).
- `source/wb_obb.c`, `source/wb_fat.c`: the OBBs extracted once; the OBB mount API answered with those folders.
- `source/wb_jni.c`: the Java side (license, OBB paths, screen size, keyboard, intro video).
- `source/wb_video.c`: the intro video (`res/raw/mf_tegra.mp4`, unpacked from the APK) with FFmpeg.
- `source/wb_keys.c`: the battle buttons (`game_keys`), ZL + ZR on the map.
- `source/wb_menu.c`, `source/wb_menu_gfx.c`: the settings screen (drawn in software into the boot console's
  framebuffer, before setup).
- `source/wb_saltynx.c`: the frame rate for SaltyNX / Status Monitor (the protocol as in NaGaa95's hl2_nx).
- FMOD Ex plays through the runtime's OpenSL ES.

## Legal

Unofficial fan project, not affiliated with or endorsed by TaleWorlds Entertainment or Nintendo. The launcher icon
is the game's own icon, © TaleWorlds, used only to identify the game. Source code under the MIT license.
The settings screen's font is EB Garamond (SIL Open Font License, `fonts/OFL.txt`); `stb_truetype` and
`stb_image` (Sean Barrett) are public domain.
