<p align="center">
  <img src="assets/menu/logo.png" alt="Mount &amp; Blade: Warband" width="520">
</p>

<h3 align="center">warband_nx: Mount &amp; Blade: Warband for Nintendo Switch</h3>

<p align="center">
  An unofficial native homebrew port of the <b>32-bit Android release</b> of Warband, which plays at <b>stock clocks</b>.
</p>

<p align="center">
  <img src="docs/screenshots/03_main_menu.jpg" alt="The game's main menu on a Switch Lite" width="760">
</p>

This repository is a wrapper. It loads the game's own Android library (`libMBExpMobile.so`) on the Switch through
the [android32](https://github.com/aks796/android32) runtime and plays Android's part around it: the window,
GLES through Mesa, sound, controllers, files. The only port-specific code is in `source/`.

**No game code or game data is included.** You need your own copy of the game (the APK and its two OBB files).

- **Version:** 1.0.3. The full campaign is playable at the console's stock clocks.
- **Languages:** English, English (UK), German, French, Spanish, Polish, Czech, Hungarian, Turkish.
- **Tested on:** Switch Lite (handheld), firmware 23.0.1, Atmosphère 1.12.2. Docked play at 1080p is supported,
  but less tested.

## Screenshots

Taken on a Switch Lite at stock clocks, with the 60 FPS limit. The number in the corner is Status Monitor's
FPS counter (through SaltyNX).

<table>
  <tr>
    <td width="50%"><img src="docs/screenshots/01_settings_screen.jpg" alt="Settings screen"><br><sub>The port's settings screen, before the game starts</sub></td>
    <td width="50%"><img src="docs/screenshots/02_start_up.jpg" alt="Loading"><br><sub>Loading: the game is starting. A black screen with a spinner in the bottom right is normal</sub></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/03_main_menu.jpg" alt="Main menu"><br><sub>The main menu</sub></td>
    <td><img src="docs/screenshots/05_controls_tab.jpg" alt="Controls tab"><br><sub><i>Options &gt; Controls</i>: the Switch Lite, in the game's language</sub></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/04_custom_battle.jpg" alt="Custom battle"><br><sub>Custom battle setup</sub></td>
    <td><img src="docs/screenshots/06_banner_selection.jpg" alt="Banner selection"><br><sub>Banner choice: L / R change the page</sub></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/07_world_map.jpg" alt="World map"><br><sub>The world map (ZL + ZR: time runs faster)</sub></td>
    <td><img src="docs/screenshots/08_world_map_overview.jpg" alt="World map, zoomed out"><br><sub>Calradia, zoomed out</sub></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/09_town_menu.jpg" alt="Town menu"><br><sub>A town's menu</sub></td>
    <td><img src="docs/screenshots/10_town_streets.jpg" alt="Town streets"><br><sub>Walking the streets</sub></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/11_town_house.jpg" alt="A house in town"><br><sub>A courtyard in town</sub></td>
    <td><img src="docs/screenshots/12_tavern.jpg" alt="Tavern"><br><sub>The tavern</sub></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/13_castle_gate.jpg" alt="Castle gate"><br><sub>At a castle's gate</sub></td>
    <td><img src="docs/screenshots/14_village.jpg" alt="Village"><br><sub>Riding to a village</sub></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/15_arena.jpg" alt="Arena"><br><sub>The arena</sub></td>
    <td><img src="docs/screenshots/16_arena_fight.jpg" alt="Arena fight"><br><sub>An arena fight</sub></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/17_field_battle.jpg" alt="Field battle"><br><sub>A field battle</sub></td>
    <td><img src="docs/screenshots/18_siege_tower.jpg" alt="Siege tower"><br><sub>A siege: behind the siege tower</sub></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/19_siege_assault.jpg" alt="Siege assault"><br><sub>A siege: the assault, from the tower</sub></td>
    <td><img src="docs/screenshots/20_siege_walls.jpg" alt="Siege on the walls"><br><sub>A siege: the fight on the walls (the heaviest scene)</sub></td>
  </tr>
</table>

---

## ⚠️ You need the 32-bit build, not the 64-bit one

There are two Android releases of Warband. **Only one of them works:**

|                 | Works with this port                     | Does not work                          |
|-----------------|------------------------------------------|----------------------------------------|
| Release         | **1.071, the NVIDIA Tegra / Shield build** | The later 64-bit release                 |
| Package         | `com.taleworlds.mbwarband`               |                                        |
| Architecture    | **32-bit, `armeabi-v7a`**                | 64-bit, `arm64-v8a`                    |
| Library in APK  | `lib/armeabi-v7a/libMBExpMobile.so`      | `lib/arm64-v8a/...` only               |
| Expansion files | `main.40.com.taleworlds.mbwarband.obb`, `patch.60.com.taleworlds.mbwarband.obb` | |

**How to check:** open the APK with any zip tool (rename it to `.zip` if needed). The right build has a
`lib/armeabi-v7a/` folder containing `libMBExpMobile.so`. The port checks the library's checksum. With any other
build it stops at start and shows a message naming the file it expected.

---

## Playing

### What you need

- A Switch running **Atmosphère** custom firmware: a version that supports your firmware (tested: Atmosphère 1.12.2
  on firmware 23.0.1). The port itself has no firmware-specific requirement. Keep sphaira up to date too.
- [sphaira](https://github.com/ITotalJustice/sphaira), to install the HOME-menu forwarder. **The game only runs
  from its own HOME-menu icon (a forwarder)**, not from the homebrew menu or the album.
- Your own **Warband 1.071 Tegra APK** and its **two OBB files**, copied as they are (do not extract them).
- Enough free space on the SD card for the OBBs **plus** their extracted copy. Set `keep_obb_files = false`
  afterwards to get about 800 MB back.

### Installing

1. Download `warband_nx.nro` from the [Releases](../../releases) page.
2. Put the files on the SD card like this:

   ```text
   sdmc:/switch/warband_nx/
   ├── warband_nx.nro
   ├── warband.apk          (any file name)
   └── obb/
       ├── main.40.com.taleworlds.mbwarband.obb
       └── patch.60.com.taleworlds.mbwarband.obb
   ```

3. **Install the forwarder:** in sphaira, go to *Homebrew → Mount & Blade: Warband → Install Forwarder*.
   Started from the homebrew menu (album or title override), the NRO only shows these instructions: the
   32-bit game program has to be installed into its own HOME-menu icon.
4. Start the new **Mount & Blade: Warband** icon on the HOME menu.
5. **The first start takes a while.** It unpacks the game's libraries from the APK and extracts both OBBs
   (they are FAT disk images) into `obb/main/` and `obb/patch/`, with a progress bar. Later starts skip this.

Everything the port writes stays in that folder: `config.ini` (the settings), `debug.log` (attach it to bug
reports) and the game's saves.

### The settings screen

Before the game starts, a settings screen in the style of the game's main menu appears, in the language you
chose. It covers:

| Setting | Choices | |
|---|---|---|
| Language | 9 languages | The game's and this screen's. The default is the console's language when the game has it, English otherwise. |
| Resolution | Auto, 720p, 1080p | Auto: 1080p if docked when the game starts, 720p in handheld. |
| Frame rate limit | 30 / 60 FPS | 30 is the game's own. 60 is smoother where the console keeps up; big battles and the world map can dip below it at stock clocks. |
| Intro video | On / Off | The NVIDIA intro (+, A or B skips it). |
| Battle buttons | Port / Game | See [Controls](#controls). |
| Map: ZL+ZR speed | Off, ×2, ×3, ×4, ×6, ×8 | How fast time runs on the world map while ZL + ZR are held. |
| Invert right stick Y | On / Off | |
| Touch screen | On / Off | |
| CPU / GPU / RAM clock | Stock or higher | **Stock is what the port is made for.** Higher clocks are there for those who want them. |
| CPU boost when loading | On / Off | 1785 MHz only during long frames (loading, saving). |
| Status Monitor FPS | On / Off | Reports the frame rate to SaltyNX (see below). |
| Keep the OBB files | On / Off | Off: each OBB is emptied once extracted. |
| This screen at start | On / Off | Off: the game starts right away. Hold **L or R** while it starts to open the screen anyway. |

The choices are saved to `config.ini`, which you can also edit by hand.

**Custom pictures:** put a `background.jpg` (or `.png`) and/or a `logo.png` in `sdmc:/switch/warband_nx/launcher/`.
They replace the built-in ones. Any size works: the background is scaled to fill the screen, and the logo keeps
its transparency.

### Controls

The game came out for the NVIDIA Shield, and the port presents the Switch controller to it as a Shield
controller. **Every button does what it does on the Shield**, matched by its label: Switch A = Shield A,
Switch + = Start, Switch − = Back, and so on.

The only change is in battle. By default, four face buttons are swapped so that a weapon is not thrown away by
accident. The settings screen's *Battle buttons* option (`button_layout` in `config.ini`) switches back to the
original layout. This affects battles only; menus, the map and the inventory are unchanged.

#### In battle

| Button | Port layout (default) | Game layout (`button_layout = game`) |
|---|---|---|
| Left stick | Move | Move |
| Right stick | Look / camera | Look / camera |
| **ZR** | Attack | Attack |
| **ZL** | Block | Block |
| **A** | **Drop weapon** | Jump |
| **B** | **Jump** | Drop weapon |
| **X** | **Use / talk / pick up / mount** | Kick |
| **Y** | **Kick** | Use / talk / pick up / mount |
| R | Equip next weapon | Equip next weapon |
| L | Equip next shield | Equip next shield |
| D-pad ↓ | Toggle weapon mode (e.g. one/two-handed, couched lance) | Toggle weapon mode |
| D-pad ← / → | Battle orders | Battle orders |
| D-pad ↑ | Quest log | Quest log |
| L3 (press left stick) | First / third person camera | First / third person camera |
| R3 (press right stick) | Zoom | Zoom |
| − | Leave the scene / retreat (Tab on PC) | Leave the scene / retreat |
| + | The game's menu | The game's menu |

Buttons you rebind in the game's own *Controls* menu stay as you set them. The port never moves a button that is
no longer on its default.

#### Everywhere else

| Button | What it does |
|---|---|
| A / B | Confirm / back in the game's menus |
| L / R | Change tabs (character, party, options...); change the page on the banner choice |
| **ZL + ZR held** (world map) | **Time runs faster**, like Ctrl + Space on PC. ×4 by default; set it on the settings screen. |
| **X** on an item (inventory, trade) | Moves the item straight to the other side (to the first empty slot) |
| **L or R held** while the game starts | Opens the settings screen even when it is turned off |
| Touch screen (handheld) | Works too, if you prefer tapping |
| HOME | Suspends the game. Coming back resumes it. |

**Text entry:** when the game asks for text (for example your character's name), the Switch keyboard opens.
The game's font only has Latin letters, so other letters are changed to their plain form (ş → s, ğ → g).

**The game speaks Switch.** The button pictures in the game's screens show the Switch's names (L, R, ZL, ZR,
+, −), and *Options > Controls* shows a Switch Lite with what each button does, in the game's language and for
the battle layout you chose. The port draws these itself and gives them to the game in place of the Shield's;
your game files are not changed.

### Good to know

- **Status Monitor FPS:** with [SaltyNX](https://github.com/masagrator/SaltyNX) installed, Status Monitor's FPS
  counter works. The port reports its frames to SaltyNX itself.
- **Saving** takes about a second, because the game builds the whole save file in one go.
- **Performance:** the port is tuned for stock clocks, and battles and the map run there. Large battles and the
  world map can still dip at times. The CPU boost while loading is on by default and only acts
  during long frames.
- **Bug reports:** attach `debug.log` (and `crash.log` if there is one) from `sdmc:/switch/warband_nx/`.

---

## Building from source

The build runs in Docker containers, so the host only needs Linux (or WSL2), `git` and Docker. Building does
**not** need the game: the APK and OBBs are only used at run time on the console.

### Requirements

- An x86-64 Linux machine or WSL2, with **git** and **Docker** (your user able to run `docker`).
- Internet access for the first build. It pulls these containers:
  - `ghcr.io/vita2hos/devcontainer/vita2hos` (the 32-bit devkitARM toolchain, used for the game program);
  - `devkitpro/devkita64` (the 64-bit toolchain, used for the launcher NRO);
- and fetches the source of these dependencies:
  - [libnx32](https://github.com/aks796/libnx32);
  - [Mesa 20.1 for 32-bit Switch](https://github.com/aks796/mesa32);
  - FFmpeg 6.1.2.
- A few GB of disk space for the containers and the dependency builds.

### Steps

```sh
git clone https://github.com/Kaays/warband_nx.git
cd warband_nx

tools/setup_deps.sh       # once: builds libnx32, Mesa and FFmpeg into deps/ and portlibs32/
                          # (--no-video: without FFmpeg; the intro video is then skipped)
./build.sh                # the 32-bit game program  -> warband_nx.nsp
./launcher/build.sh       # the launcher, carrying it -> launcher/warband_nx.nro
```

`launcher/warband_nx.nro` is the only file you need on the console. It carries `warband_nx.nsp` inside it.
To update a build later, run `git pull && ./build.sh && ./launcher/build.sh`. Run `tools/setup_deps.sh` again
only when a dependency changes.

To package a release, run `tools/make_release.sh`. It writes `dist/warband_nx.nro` and `SHA256SUMS`, and uses
the notes in `docs/releases/v<version>.md`.

### What is in the repository

| Path | |
|---|---|
| `source/` | The port: everything specific to Warband (see below) |
| `runtime/` | The android32 runtime: ELF loader, bionic/libc bridge, Android NDK APIs, GLES via Mesa, OpenSL ES, setup |
| `launcher/` | The launcher NRO's makefile and icon |
| `assets/menu/` | The settings screen's background and logo (built into the program) |
| `fonts/` | EB Garamond for the settings screen (SIL OFL) |
| `tools/` | Dependency setup, the FFmpeg build, the release script |

Game files are kept out by `.gitignore` (`*.apk`, `*.obb`, `*.so`). Never commit them.

### How it works

- `source/wb_main.c`: loads `libfmodex.so`, then `libMBExpMobile.so`. It plays Android's part for a
  NativeActivity: onCreate, the lifecycle, the window, the input queue, HOME and sleep. It also NOPs the shadow
  pass's extra buffer swaps.
- `source/wb_input.c`: touch and controllers as Android input events, in the Shield controller's layout. Also the
  ZL + ZR combination and the Switch keyboard for text.
- `source/wb_keys.c`: the battle-button layout (`game_keys`) and the world map's fast-forward (a hook on
  `Game::tick`).
- `source/wb_obb.c`, `source/wb_fat.c`: extract the OBB FAT images once, and answer the OBB mount API with those
  folders.
- `source/wb_jni.c`: the Java side (licence, OBB paths, screen size, keyboard, intro video).
- `source/wb_video.c`: the intro video with FFmpeg, played while the game compiles its shaders.
- `source/wb_libc.c`: buffered save-file writes (the game writes a save one value at a time) and the memory report.
- `source/wb_gl.c`: GL wrappers (the video's timing during loading, and skipping swaps of empty frames).
- `source/wb_menu.c`, `source/wb_menu_gfx.c`: the settings screen, drawn in software into the boot console's
  framebuffer before the game starts.
- `source/wb_clock.c`: the optional CPU, GPU and RAM clocks.
- `source/wb_saltynx.c`: the frame rate for SaltyNX / Status Monitor (the same protocol as NaGaa95's hl2_nx).
- FMOD Ex plays through the runtime's OpenSL ES.

---

## Credits

- **TaleWorlds Entertainment** made Mount & Blade: Warband.
- [android32](https://github.com/aks796/android32), [libnx32](https://github.com/aks796/libnx32) and
  [mesa32](https://github.com/aks796/mesa32): the 32-bit Android-on-Switch runtime and its libraries.
- [vita2hos](https://github.com/xerpi/vita2hos) for the AArch32 toolchain container.
- NaGaa95's [hl2_nx](https://github.com/NaGaa95/hl2_nx), for the SaltyNX FPS protocol.
- [EB Garamond](https://github.com/georgd/EB-Garamond) by Georg Duffner (SIL Open Font License, `fonts/OFL.txt`).
- [stb_truetype and stb_image](https://github.com/nothings/stb) by Sean Barrett (public domain).
- DejaVu Sans Bold (Bitstream Vera licence, `fonts/DejaVu-LICENSE.txt`) for the letters on the button pictures.
- FFmpeg (LGPL) for the intro video.

## Legal

This is an unofficial fan project, not affiliated with or endorsed by TaleWorlds Entertainment, NVIDIA or
Nintendo. The source code is under the MIT license.

The launcher icon and the settings screen's background and logo (`launcher/icon.jpg`, `assets/menu/`) are
TaleWorlds' artwork, © TaleWorlds Entertainment. They are used only to identify the game and are not game data.
The port runs only with a copy of the game you own: no game code, data or OBB content is in this repository or
in the release.
