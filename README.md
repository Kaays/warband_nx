# warband_nx — Mount & Blade: Warband for Nintendo Switch

An **unofficial** native Nintendo Switch port of the **32-bit Android (armeabi-v7a) release of Mount & Blade:
Warband 1.071, NVIDIA Tegra build** (`com.taleworlds.mbwarband`), on the
[android32](https://github.com/aks796/android32) runtime. **Work in progress: not playable yet.**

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

## Build

Linux with git and Docker:

```sh
tools/setup_deps.sh          # once: libnx32 and Mesa
./build.sh                   # -> warband_nx.nsp
./launcher/build.sh          # -> launcher/warband_nx.nro
```

## How it works

- `source/wb_main.c`: loads `libfmodex.so` then `libMBExpMobile.so`, and plays Android's part for a
  NativeActivity (onCreate, the lifecycle, the window, the input queue, HOME/sleep).
- `source/wb_input.c`: the AInputQueue; touch and controllers as Android events (the Shield controller layout).
- `source/wb_obb.c`, `source/wb_fat.c`: the OBBs extracted once; the OBB mount API answered with those folders.
- `source/wb_jni.c`: the Java side (license, OBB paths, screen size).
- FMOD Ex plays through the runtime's OpenSL ES.

## Legal

Unofficial fan project, not affiliated with or endorsed by TaleWorlds Entertainment or Nintendo. The launcher icon
is the game's own icon, © TaleWorlds, used only to identify the game. Source code under the MIT license.
