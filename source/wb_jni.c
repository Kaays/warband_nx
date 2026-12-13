/* wb_jni.c -- the Java side of Warband, answered in C.
 *
 * The game is a NativeActivity: its Java class (MBNativeActivity) only does
 * what native code cannot -- the license check, the OBB mount, the soft
 * keyboard, the intro video. The game reads it through the activity object
 * (ANativeActivity.clazz, wb_main.c), by these names (libMBExpMobile.so):
 *   fields   screenWidth, screenHeight; checked_license, is_licensed,
 *            responseData, signedData, signature (the license response);
 *            main_obb_mounted_path, patch_obb_mounted_path (set by
 *            mount_obb_files on a phone)
 *   methods  check_strict, mount_obb_files, show_soft_keyboard,
 *            hide_soft_keyboard, play_intro_video, get_unicode_char,
 *            pause_app; and getSystemService("window").getDefaultDisplay()
 *            .getRotation() for the screen's turn.
 * The license is answered as checked and good; the OBBs as mounted at the
 * folders the setup extracted them to (wb_obb.c). Anything else is logged
 * once by the runtime as unhandled ("[jni] unhandled ...": the to-do list).
 * MIT.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "jni.h"
#include "rt_window.h"
#include "util.h"

#include "dcr_boost.h"
#include "wb.h"

#define ACT "com/taleworlds/mbwarband/MBNativeActivity"

/* ------------------------------------------------------------ helpers
 * Strings handed to the game are immortal, one per value: an engine that
 * does GetStringUTFChars, DeleteLocalRef, then uses the chars would read
 * freed memory on the runtime (whose chars are the string's own buffer). */
static jvalue ret_str(const char *s) {
  static struct {
    char *val;
    JObj *o;
  } cache[32];
  static int n;
  static Mutex lock;
  if (!s)
    return jv_l(NULL);
  mutexLock(&lock);
  for (int i = 0; i < n; i++)
    if (!strcmp(cache[i].val, s)) {
      JObj *o = cache[i].o;
      mutexUnlock(&lock);
      return jv_l(o);
    }
  JObj *o = jni_str(s);
  if (o) {
    o->immortal = 1;
    if (n < (int)(sizeof cache / sizeof cache[0])) {
      cache[n].val = strdup(s);
      cache[n].o = o;
      if (cache[n].val)
        n++;
    }
  }
  mutexUnlock(&lock);
  return jv_l(o);
}

void *wb_activity(void) { return jni_singleton(ACT); }

/* ------------------------------------------------------------ fields */
static jvalue f_screen_w(JObj *self, const JField *f) {
  (void)self, (void)f;
  int w = 1280, h = 720;
  dcr_window_size(&w, &h);
  return jv_i(w);
}

static jvalue f_screen_h(JObj *self, const JField *f) {
  (void)self, (void)f;
  int w = 1280, h = 720;
  dcr_window_size(&w, &h);
  return jv_i(h);
}

static jvalue f_true(JObj *self, const JField *f) {
  (void)self;
  debugPrintf("[jni] %s read: true\n", f->name);
  /* The main menu reads the licence: the start-up's load is over. */
  if (!strcmp(f->name, "is_licensed")) {
    dcr_launch_ready();
    wb_input_set_ready();
    wb_keys_apply(); /* the controls are loaded by now (initialize_stuff) */
  }
  return jv_z(1);
}

static jvalue f_empty(JObj *self, const JField *f) {
  (void)self, (void)f;
  return ret_str("");
}

static jvalue f_main_obb(JObj *self, const JField *f) {
  (void)self, (void)f;
  return ret_str(wb_obb_mount_path(0));
}

static jvalue f_patch_obb(JObj *self, const JField *f) {
  (void)self, (void)f;
  return ret_str(wb_obb_mount_path(1));
}

/* ------------------------------------------------------------ methods */
static JNI_H_DECL(h_log_void) {
  (void)self, (void)a;
  debugPrintf("[jni] %s.%s()\n", m->cls->name, m->name);
  return jv_none();
}

static JNI_H_DECL(h_intro_video) {
  (void)self, (void)a;
  debugPrintf("[jni] %s.%s()\n", m->cls->name, m->name);
  wb_video_request();
  return jv_none();
}

static JNI_H_DECL(h_show_keyboard) {
  (void)self, (void)a;
  debugPrintf("[jni] %s.%s(): the console's keyboard\n", m->cls->name, m->name);
  wb_input_show_keyboard();
  return jv_none();
}

static JNI_H_DECL(h_hide_keyboard) {
  (void)self, (void)a;
  debugPrintf("[jni] %s.%s()\n", m->cls->name, m->name);
  wb_input_hide_keyboard();
  return jv_none();
}

static JNI_H_DECL(h_window_manager) {
  (void)self, (void)a, (void)m;
  return jv_l(jni_singleton("android/view/WindowManager"));
}

static JNI_H_DECL(h_display) {
  (void)self, (void)a, (void)m;
  return jv_l(jni_singleton("android/view/Display"));
}

/* get_unicode_char(InputEvent): KeyEvent.getUnicodeChar for text input;
 * the controllers type nothing. */
static JNI_H_DECL(h_unicode_char) {
  (void)self, (void)a, (void)m;
  return jv_i(0);
}

typedef struct {
  const char *name;
  const char *cls; /* NULL: any class */
  JMethodFn fn;
} WbMethod;

static const WbMethod k_methods[] = {
    /* the activity */
    {"check_strict", NULL, h_log_void},
    {"mount_obb_files", NULL, h_log_void},
    {"show_soft_keyboard", NULL, h_show_keyboard},
    {"hide_soft_keyboard", NULL, h_hide_keyboard},
    {"play_intro_video", NULL, h_intro_video},
    {"pause_app", NULL, h_log_void},
    {"get_unicode_char", NULL, h_unicode_char},
    {"finish", NULL, h_log_void},
    /* the screen's turn: landscape, as the Shield's natural orientation */
    {"getSystemService", NULL, h_window_manager},
    {"getDefaultDisplay", NULL, h_display},
    {"getRotation", NULL, jni_h_zero},
};

#define NMETHODS (sizeof k_methods / sizeof k_methods[0])

static int is_class(const JMethod *m, const JObj *self, const char *cls) {
  if (!strcmp(m->cls->name, cls))
    return 1;
  return self && self->cls && jni_is(self, cls);
}

int port_jni_invoke(JObj *self, JMethod *m, const jvalue *args, jvalue *out) {
  for (unsigned i = 0; i < NMETHODS; i++) {
    const WbMethod *e = &k_methods[i];
    if (strcmp(e->name, m->name))
      continue;
    if (e->cls && !is_class(m, self, e->cls))
      continue;
    if (g_jni_log)
      debugPrintf("[jni] %s.%s%s (wb)\n", m->cls->name, m->name, m->sig);
    *out = e->fn(self, args, m);
    return 1;
  }
  /* An unhandled String getter: the immortal "" (see ret_str), logged once. */
  const char *r = strchr(m->sig, ')');
  if (r && !strcmp(r + 1, "Ljava/lang/String;")) {
    if (!m->warned) {
      ((JMethod *)m)->warned = 1;
      debugPrintf("[jni] unhandled %s%s.%s%s: \"\"\n", m->is_static ? "static " : "", m->cls->name,
                  m->name, m->sig);
    }
    *out = ret_str("");
    return 1;
  }
  return 0;
}

/* ------------------------------------------------------------ the tables */
const JMethodDef jni_method_defs[] = {{NULL, NULL, NULL, NULL}};

const JFieldDef jni_field_defs[] = {
    {ACT, "screenWidth", f_screen_w, 0, NULL},
    {ACT, "screenHeight", f_screen_h, 0, NULL},
    {ACT, "checked_license", f_true, 0, NULL},
    {ACT, "is_licensed", f_true, 0, NULL},
    {ACT, "responseData", f_empty, 0, NULL},
    {ACT, "signedData", f_empty, 0, NULL},
    {ACT, "signature", f_empty, 0, NULL},
    {ACT, "main_obb_mounted_path", f_main_obb, 0, NULL},
    {ACT, "patch_obb_mounted_path", f_patch_obb, 0, NULL},
    {"android/os/Build$VERSION", "SDK_INT", NULL, 16, NULL},
    {"android/content/Context", "WINDOW_SERVICE", NULL, 0, "window"},
    {NULL, NULL, NULL, 0, NULL},
};

/* The activity is a NativeActivity, an Activity, a Context. */
const char *const jni_class_supers[][2] = {
    {ACT, "android/app/NativeActivity"},
    {"android/app/NativeActivity", "android/app/Activity"},
    {"android/app/Activity", "android/content/Context"},
    {NULL, NULL},
};

const char *const jni_missing_classes[] = {NULL};
