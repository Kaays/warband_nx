#---------------------------------------------------------------------------------
# Mount & Blade: Warband -- Nintendo Switch wrapper (32-bit / AArch32, android32)
#
# Ships NO game code and NO game assets: the player's own APK (1.071, NVIDIA
# Tegra build) and OBB files are read at run time. Build with ./build.sh (the
# toolchain container).
#---------------------------------------------------------------------------------
TARGET               := warband_nx
PORT_NPDM_PROGRAM_ID := 0x01000000000010C8
PORT_NPDM_VERSION    := 0.1.0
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

include runtime/runtime.mk
