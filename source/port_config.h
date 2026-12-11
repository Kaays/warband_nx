/* port_config.h -- Mount & Blade: Warband for Switch (android32).
 *
 * The Android release 1.071 built for NVIDIA Tegra (com.taleworlds.mbwarband,
 * the Shield build): lib/armeabi-v7a/libMBExpMobile.so (the game, a
 * NativeActivity with android_native_app_glue, GLES 2, S3TC textures) and
 * libfmodex.so (FMOD Ex, OpenSL ES output). The Java side is thin: the
 * license check, the OBB mount and the intro video (wb_jni.c answers it).
 * MIT.
 */
#ifndef PORT_CONFIG_H
#define PORT_CONFIG_H

#define PORT_TITLE   "Mount & Blade: Warband"
#define PORT_NAME    "warband_nx"
#define PORT_PACKAGE "com.taleworlds.mbwarband"

/* The game's library and the build it must be (its CRC-32 is the APK
 * entry's, which the setup stamps). FMOD Ex loads first: the game imports
 * FMOD from it. */
#define WB_LIB           "libMBExpMobile.so"
#define WB_LIB_CRC32     0x6a2a451dUL
#define WB_LIB_SIZE      4037868UL
#define WB_FMOD_LIB      "libfmodex.so"
#define WB_VERSION       "1.071"

/* The expansion files: FAT images the game has Android mount
 * (AStorageManager_mountObb, no key). The setup extracts each once into a
 * folder of the same name without ".obb" stem (wb_obb.c), which is what the
 * game is told is mounted. */
#define WB_OBB_MAIN      "main.40." PORT_PACKAGE ".obb"
#define WB_OBB_PATCH     "patch.60." PORT_PACKAGE ".obb"
#define WB_OBB_MAIN_DIR  "obb/main"
#define WB_OBB_PATCH_DIR "obb/patch"
/* What the game is told the mount points are: Android paths, which the
 * runtime turns into <game folder>/obb/main and obb/patch (dcr_path.c). */
#define WB_OBB_ANDROID   "/sdcard/Android/obb/" PORT_PACKAGE "/"

/* The game's data is about 40 MB of .bss over a 4 MB library: more than the
 * default 32 MB code region per module. */
#define PORT_SO_REGION_BYTES (64u * 1024 * 1024)

/* FMOD Ex plays through OpenSL ES (it dlopens libOpenSLES.so): the runtime's
 * OpenSL ES on audout (opensles.c). */
#define RT_OPENSLES 1

/* The game draws on its own thread (android_main) and ends each frame with
 * eglSwapBuffers: that is where the CPU boost's frame ends. */
#define RT_GL_SWAP_ENDS_FRAME 1

#endif /* PORT_CONFIG_H */
