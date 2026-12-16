#---------------------------------------------------------------------------------
# Mount & Blade: Warband -- Nintendo Switch wrapper (32-bit / AArch32, android32)
#
# Ships NO game code and NO game assets: the player's own APK (1.071, NVIDIA
# Tegra build) and OBB files are read at run time. Build with ./build.sh (the
# toolchain container).
#---------------------------------------------------------------------------------
TARGET               := warband_nx
PORT_NPDM_PROGRAM_ID := 0x01000000000010C8
PORT_NPDM_VERSION    := 1.0.3
# The main thread is Android's UI thread here (input, HOME/sleep); the game
# runs on its own android_main thread.
PORT_NPDM_MAIN_STACK := 0x200000
# 32-bit address space without the alias region (as a8r): the heap region,
# and with it the memory a 32-bit process may use, is 1 GiB otherwise.
# Hardware 2026-12-12: the game ran out of the 1 GiB at the start-region
# choice (game 514 MB + GPU/Mesa/runtime 466 MB).
PORT_NPDM_ADDRSPACE  := 2
# The engine reads many small files (the extracted OBBs) with small freads.
PORT_CFLAGS += -DRT_STDIO_READ_BUF=65536
# Thread stacks of 4 MB at least: Stats_window::check (the character screen's
# statistics) puts 1.15 MB on its thread's stack, past the runtime's 1 MB.
PORT_CFLAGS += -DRT_PTHREAD_DEFAULT_STACK=0x400000 -DRT_PTHREAD_MIN_STACK=0x400000
# The settings screen shows it under the logo.
PORT_CFLAGS += -DWB_PORT_VERSION=\"$(PORT_NPDM_VERSION)\"

# The intro video (res/raw/mf_tegra.mp4): with FFmpeg (tools/build_ffmpeg.sh,
# run by tools/setup_deps.sh) and Mesa in portlibs32/; without them the game
# goes on as if it had played.
ifneq ($(and $(wildcard $(CURDIR)/portlibs32/lib/libavcodec.a),$(wildcard $(CURDIR)/portlibs32/lib/libEGL.a)),)
WB_VIDEO := 1
PORT_CFLAGS += -DWB_VIDEO=1
PORT_LIBS += -L$(CURDIR)/portlibs32/lib -lavformat -lavcodec -lavutil
else
WB_VIDEO := 0
endif
PORT_STAMP := $(PORT_STAMP)-video$(WB_VIDEO)

include runtime/runtime.mk

# FFmpeg assumes int-sized enums; devkitARM defaults to short ones. The one
# file that touches FFmpeg's structs is built like FFmpeg (wb_video_ff.h).
$(BUILD)/wb_video_ff.o: CFLAGS += -fno-short-enums

# The settings screen's pictures, built in (wb_menu_art.S .incbin's them).
$(BUILD)/wb_menu_art.o: $(wildcard assets/menu/*)
# The Options > Controls pictures (tools/make_gamepad_layout.py writes both).
$(BUILD)/wb_gamepad_art.o: $(wildcard assets/gamepad/*)

# The settings screen shows PORT_NPDM_VERSION (WB_PORT_VERSION above): built
# again when this file changes, or a new version keeps showing the old one.
$(BUILD)/wb_menu.o: Makefile
