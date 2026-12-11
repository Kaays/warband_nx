/* wb_input.c -- Android input for a NativeActivity: the AInputQueue, the
 * events in it, and the Switch's touch screen and controllers as those
 * events.
 *
 * The game's android_native_app_glue attaches the queue to its looper
 * (AInputQueue_attachLooper, ident LOOPER_ID_INPUT) and, when the looper
 * reports it, takes events (getEvent / preDispatchEvent / finishEvent) into
 * android_handle_input. The queue here is a list plus one of the runtime's
 * pipes with a byte per event, so the runtime's looper sees it readable
 * (android_ndk.c, bionic_io.c).
 *
 * An event is the runtime's RtInputEvent (type, device, action, key code,
 * meta: its AInputEvent_getType / AKeyEvent_* read those) with what a motion
 * event adds. The game reads (android_handle_input):
 *   keys      AKeyEvent_getKeyCode / getAction;
 *   touch     source TOUCHSCREEN (0x1002): action, pointers, x, y;
 *   joystick  source JOYSTICK (0x01000010): AXIS_X/Y (left stick), Z/RZ
 *             (right stick, the Shield's layout), LTRIGGER/RTRIGGER and
 *             GAS/BRAKE, HAT_X/HAT_Y (the d-pad).
 * So the controller is the NVIDIA Shield controller the build was made for:
 *   A B X Y         BUTTON_A B X Y      L R      BUTTON_L1 R1
 *   ZL ZR           BUTTON_L2 R2 + the trigger axes
 *   L3 R3           BUTTON_THUMBL THUMBR
 *   +               BUTTON_START        -        BACK
 *   d-pad           HAT_X / HAT_Y
 * MIT.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <sys/types.h>

#include "rt_pad.h"
#include "rt_window.h"
#include "util.h"

#include "wb.h"

/* The runtime's (bionic_io.c, android_ndk.c). */
int b_pipe(int fds[2]);
ssize_t b_read(int fd, void *buf, size_t n);
ssize_t b_write(int fd, const void *buf, size_t n);
typedef int (*ALooper_callbackFunc)(int fd, int events, void *data);
int b_ALooper_addFd(void *l, int fd, int ident, int events, ALooper_callbackFunc cb, void *data);
int b_ALooper_removeFd(void *l, int fd);

/* ---------------------------------------------------------------- events */
enum { AINPUT_EVENT_TYPE_KEY = 1, AINPUT_EVENT_TYPE_MOTION = 2 };
enum {
  AINPUT_SOURCE_KEYBOARD = 0x101,
  AINPUT_SOURCE_GAMEPAD = 0x401,
  AINPUT_SOURCE_TOUCHSCREEN = 0x1002,
  AINPUT_SOURCE_JOYSTICK = 0x01000010,
};
enum {
  AMOTION_EVENT_ACTION_DOWN = 0,
  AMOTION_EVENT_ACTION_UP = 1,
  AMOTION_EVENT_ACTION_MOVE = 2,
  AMOTION_EVENT_ACTION_POINTER_DOWN = 5,
  AMOTION_EVENT_ACTION_POINTER_UP = 6,
};
enum {
  AXIS_X = 0, AXIS_Y = 1, AXIS_Z = 11, AXIS_RX = 12, AXIS_RY = 13, AXIS_RZ = 14,
  AXIS_HAT_X = 15, AXIS_HAT_Y = 16, AXIS_LTRIGGER = 17, AXIS_RTRIGGER = 18,
  AXIS_GAS = 22, AXIS_BRAKE = 23, AXIS_COUNT = 48,
};
enum {
  AKEYCODE_BACK = 4,
  AKEYCODE_BUTTON_A = 96, AKEYCODE_BUTTON_B = 97, AKEYCODE_BUTTON_X = 99, AKEYCODE_BUTTON_Y = 100,
  AKEYCODE_BUTTON_L1 = 102, AKEYCODE_BUTTON_R1 = 103, AKEYCODE_BUTTON_L2 = 104, AKEYCODE_BUTTON_R2 = 105,
  AKEYCODE_BUTTON_THUMBL = 106, AKEYCODE_BUTTON_THUMBR = 107, AKEYCODE_BUTTON_START = 108,
};

#define MAX_POINTERS 10
#define DEV_TOUCH 0
#define DEV_PAD 1

typedef struct WbEvent {
  /* the runtime's RtInputEvent, field for field (android_ndk.c reads these) */
  int32_t type;
  int32_t device_id;
  int32_t action;
  int32_t key_code;
  int32_t meta_state;
  /* motion events */
  int32_t source;
  int32_t count;
  int32_t ids[MAX_POINTERS];
  float x[MAX_POINTERS], y[MAX_POINTERS];
  float axis[AXIS_COUNT];
  struct WbEvent *next;
} WbEvent;

/* ---------------------------------------------------------------- queue */
typedef struct {
  Mutex m;
  WbEvent *head, *tail;
  int rfd, wfd;
  void *looper;
  unsigned pending;
} WbQueue;

static WbQueue g_q;

void *wb_input_queue(void) { return &g_q; }

static void push(WbEvent *e) {
  if (g_q.rfd <= 0)
    goto drop;
  mutexLock(&g_q.m);
  if (g_q.pending > 256) { /* nobody reads (the game is loading): keep the newest */
    mutexUnlock(&g_q.m);
    goto drop;
  }
  e->next = NULL;
  if (g_q.tail)
    g_q.tail->next = e;
  else
    g_q.head = e;
  g_q.tail = e;
  g_q.pending++;
  mutexUnlock(&g_q.m);
  char b = 1;
  b_write(g_q.wfd, &b, 1);
  return;
drop:
  free(e);
}

static WbEvent *new_event(int type, int source, int device) {
  WbEvent *e = calloc(1, sizeof *e);
  if (e) {
    e->type = type;
    e->source = source;
    e->device_id = device;
  }
  return e;
}

void b_AInputQueue_attachLooper(WbQueue *q, void *looper, int ident, ALooper_callbackFunc cb, void *data) {
  q->looper = looper;
  b_ALooper_addFd(looper, q->rfd, ident, 1 /* ALOOPER_EVENT_INPUT */, cb, data);
  debugPrintf("[input] queue attached to looper %p (ident %d)\n", looper, ident);
}

void b_AInputQueue_detachLooper(WbQueue *q) {
  if (q->looper)
    b_ALooper_removeFd(q->looper, q->rfd);
  q->looper = NULL;
}

int32_t b_AInputQueue_getEvent(WbQueue *q, WbEvent **out) {
  mutexLock(&q->m);
  WbEvent *e = q->head;
  if (e) {
    q->head = e->next;
    if (!q->head)
      q->tail = NULL;
    q->pending--;
  }
  mutexUnlock(&q->m);
  if (!e) {
    if (out)
      *out = NULL;
    return -1;
  }
  char b;
  b_read(q->rfd, &b, 1); /* its byte: written right after it was queued */
  if (out)
    *out = e;
  return 0;
}

int32_t b_AInputQueue_preDispatchEvent(WbQueue *q, WbEvent *e) {
  (void)q, (void)e;
  return 0; /* no IME */
}

void b_AInputQueue_finishEvent(WbQueue *q, WbEvent *e, int handled) {
  (void)q, (void)handled;
  free(e);
}

/* ------------------------------------------------------- event getters */
int32_t b_AInputEvent_getSource(const WbEvent *e) { return e ? e->source : 0; }
int32_t b_AMotionEvent_getAction(const WbEvent *e) { return e ? e->action : 0; }
size_t b_AMotionEvent_getPointerCount(const WbEvent *e) { return e && e->type == AINPUT_EVENT_TYPE_MOTION ? (size_t)(e->count > 0 ? e->count : 1) : 0; }

int32_t b_AMotionEvent_getPointerId(const WbEvent *e, size_t i) {
  return e && i < MAX_POINTERS && (int)i < e->count ? e->ids[i] : 0;
}

float b_AMotionEvent_getX(const WbEvent *e, size_t i) {
  if (!e)
    return 0;
  if (e->source == AINPUT_SOURCE_JOYSTICK)
    return e->axis[AXIS_X];
  return i < MAX_POINTERS ? e->x[i] : 0;
}

float b_AMotionEvent_getY(const WbEvent *e, size_t i) {
  if (!e)
    return 0;
  if (e->source == AINPUT_SOURCE_JOYSTICK)
    return e->axis[AXIS_Y];
  return i < MAX_POINTERS ? e->y[i] : 0;
}

float b_AMotionEvent_getAxisValue(const WbEvent *e, int32_t axis, size_t i) {
  if (!e || axis < 0 || axis >= AXIS_COUNT)
    return 0;
  if (e->source != AINPUT_SOURCE_JOYSTICK) {
    if (axis == AXIS_X)
      return b_AMotionEvent_getX(e, i);
    if (axis == AXIS_Y)
      return b_AMotionEvent_getY(e, i);
    if (axis == 2) /* AXIS_PRESSURE */
      return 1.0f;
    return 0;
  }
  return e->axis[axis];
}

/* ---------------------------------------------------------------- touch */
static HidTouchScreenState g_touch_old;

static void touch_event(int action, const HidTouchScreenState *st, int w, int h) {
  WbEvent *e = new_event(AINPUT_EVENT_TYPE_MOTION, AINPUT_SOURCE_TOUCHSCREEN, DEV_TOUCH);
  if (!e)
    return;
  e->action = action;
  int n = st->count < MAX_POINTERS ? st->count : MAX_POINTERS;
  e->count = n;
  for (int i = 0; i < n; i++) {
    e->ids[i] = (int32_t)st->touches[i].finger_id;
    e->x[i] = (float)st->touches[i].x * (float)w / 1280.0f;
    e->y[i] = (float)st->touches[i].y * (float)h / 720.0f;
  }
  push(e);
}

static int find_finger(const HidTouchScreenState *st, u32 id) {
  for (int i = 0; i < st->count && i < MAX_POINTERS; i++)
    if (st->touches[i].finger_id == id)
      return i;
  return -1;
}

/* Android's sequence: DOWN for the first finger, POINTER_DOWN for more,
 * MOVE with every finger, POINTER_UP / UP as they lift (each event lists the
 * fingers down at that moment, the lifting one included). */
static void poll_touch(void) {
  HidTouchScreenState st = {0};
  if (!hidGetTouchScreenStates(&st, 1))
    return;
  if (!g_wb_cfg.touch)
    st.count = 0;
  if (st.count > MAX_POINTERS)
    st.count = MAX_POINTERS;
  int w = 1280, h = 720;
  dcr_window_size(&w, &h);
  HidTouchScreenState cur = g_touch_old;

  /* lifted fingers */
  for (int i = 0; i < cur.count;) {
    if (find_finger(&st, cur.touches[i].finger_id) < 0) {
      int act = cur.count == 1 ? AMOTION_EVENT_ACTION_UP : AMOTION_EVENT_ACTION_POINTER_UP | (i << 8);
      touch_event(act, &cur, w, h);
      memmove(&cur.touches[i], &cur.touches[i + 1], (size_t)(cur.count - i - 1) * sizeof cur.touches[0]);
      cur.count--;
    } else {
      i++;
    }
  }
  /* fingers that moved */
  int moved = 0;
  for (int i = 0; i < cur.count; i++) {
    int j = find_finger(&st, cur.touches[i].finger_id);
    if (j >= 0 && (st.touches[j].x != cur.touches[i].x || st.touches[j].y != cur.touches[i].y)) {
      cur.touches[i].x = st.touches[j].x;
      cur.touches[i].y = st.touches[j].y;
      moved = 1;
    }
  }
  if (moved)
    touch_event(AMOTION_EVENT_ACTION_MOVE, &cur, w, h);
  /* new fingers */
  for (int j = 0; j < st.count; j++) {
    if (find_finger(&cur, st.touches[j].finger_id) >= 0 || cur.count >= MAX_POINTERS)
      continue;
    cur.touches[cur.count] = st.touches[j];
    cur.count++;
    int act = cur.count == 1 ? AMOTION_EVENT_ACTION_DOWN
                             : AMOTION_EVENT_ACTION_POINTER_DOWN | ((cur.count - 1) << 8);
    touch_event(act, &cur, w, h);
  }
  g_touch_old = cur;
}

/* ---------------------------------------------------------------- pad */
static PadState g_pad;

static const struct {
  u64 button;
  int key;
} k_keys[] = {
    {HidNpadButton_A, AKEYCODE_BUTTON_A},       {HidNpadButton_B, AKEYCODE_BUTTON_B},
    {HidNpadButton_X, AKEYCODE_BUTTON_X},       {HidNpadButton_Y, AKEYCODE_BUTTON_Y},
    {HidNpadButton_L, AKEYCODE_BUTTON_L1},      {HidNpadButton_R, AKEYCODE_BUTTON_R1},
    {HidNpadButton_ZL, AKEYCODE_BUTTON_L2},     {HidNpadButton_ZR, AKEYCODE_BUTTON_R2},
    {HidNpadButton_StickL, AKEYCODE_BUTTON_THUMBL}, {HidNpadButton_StickR, AKEYCODE_BUTTON_THUMBR},
    {HidNpadButton_Plus, AKEYCODE_BUTTON_START}, {HidNpadButton_Minus, AKEYCODE_BACK},
};
#define NKEYS (sizeof k_keys / sizeof k_keys[0])

static void key_event(int code, int down) {
  WbEvent *e = new_event(AINPUT_EVENT_TYPE_KEY, AINPUT_SOURCE_GAMEPAD | AINPUT_SOURCE_KEYBOARD, DEV_PAD);
  if (!e)
    return;
  e->action = down ? 0 : 1;
  e->key_code = code;
  push(e);
  debugPrintf("[input] key %d %s\n", code, down ? "down" : "up");
}

static float dead(float v) {
  const float dz = 0.15f;
  if (v > -dz && v < dz)
    return 0;
  return v;
}

static float g_axes_old[AXIS_COUNT];

static void poll_pad(void) {
  padUpdate(&g_pad);
  float s[4] = {0};
  u64 held = rt_pad_read(&g_pad, s);
  static u64 prev;
  for (unsigned i = 0; i < NKEYS; i++) {
    int now = (held & k_keys[i].button) != 0, was = (prev & k_keys[i].button) != 0;
    if (now != was)
      key_event(k_keys[i].key, now);
  }
  prev = held;

  float ax[AXIS_COUNT] = {0};
  ax[AXIS_X] = dead(s[0]);
  ax[AXIS_Y] = -dead(s[1]); /* Android: down is positive */
  ax[AXIS_Z] = dead(s[2]);
  ax[AXIS_RZ] = g_wb_cfg.invert_y ? dead(s[3]) : -dead(s[3]);
  ax[AXIS_LTRIGGER] = ax[AXIS_BRAKE] = (held & HidNpadButton_ZL) ? 1.0f : 0.0f;
  ax[AXIS_RTRIGGER] = ax[AXIS_GAS] = (held & HidNpadButton_ZR) ? 1.0f : 0.0f;
  ax[AXIS_HAT_X] = (held & HidNpadButton_Left) ? -1.0f : (held & HidNpadButton_Right) ? 1.0f : 0.0f;
  ax[AXIS_HAT_Y] = (held & HidNpadButton_Up) ? -1.0f : (held & HidNpadButton_Down) ? 1.0f : 0.0f;
  if (!memcmp(ax, g_axes_old, sizeof ax))
    return;
  memcpy(g_axes_old, ax, sizeof ax);
  WbEvent *e = new_event(AINPUT_EVENT_TYPE_MOTION, AINPUT_SOURCE_JOYSTICK, DEV_PAD);
  if (!e)
    return;
  e->action = AMOTION_EVENT_ACTION_MOVE;
  e->count = 1;
  memcpy(e->axis, ax, sizeof ax);
  push(e);
}

/* ---------------------------------------------------------------- setup */
void wb_input_init(void) {
  mutexInit(&g_q.m);
  int fds[2];
  if (b_pipe(fds) == 0) {
    g_q.rfd = fds[0];
    g_q.wfd = fds[1];
  } else {
    debugPrintf("[input] no pipe for the input queue: no input\n");
  }
  rt_pad_setup(1, 1);
  padInitializeDefault(&g_pad);
  hidInitializeTouchScreen();
  debugPrintf("[input] queue fds %d/%d, touch %s\n", g_q.rfd, g_q.wfd, g_wb_cfg.touch ? "on" : "off");
}

void wb_input_poll(void) {
  poll_touch();
  poll_pad();
}
