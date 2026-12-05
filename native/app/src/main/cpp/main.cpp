#include <android_native_app_glue.h>
#include <android/log.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <chrono>
#include <algorithm>
#include <cmath>
#include "engine.h"

#ifndef EGL_OPENGL_ES3_BIT
#define EGL_OPENGL_ES3_BIT 0x40
#endif

struct Touch { int id = -1; float sx = 0, sy = 0, x = 0, y = 0; };

struct State {
  EGLDisplay dpy = EGL_NO_DISPLAY;
  EGLSurface surf = EGL_NO_SURFACE;
  EGLContext ctx = EGL_NO_CONTEXT;
  bool active = false;
  int w = 1, h = 1;
  Camera cam;
  Scene scene;
  Renderer ren;
  UI ui;
  Player player;
  bool spawned = false;
  float face = 0;
  Settings set, def;
  float fps = 60;
  Touch mt, lt;  // move (left half) and look (right half)
};
static State S;

static bool initEGL(ANativeWindow* win) {
  S.dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
  eglInitialize(S.dpy, nullptr, nullptr);
  const EGLint a[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
                      EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
  EGLConfig cfg = nullptr;
  EGLint n = 0;
  if (!eglChooseConfig(S.dpy, a, &cfg, 1, &n) || n == 0) return false;
  S.surf = eglCreateWindowSurface(S.dpy, cfg, win, nullptr);
  const EGLint ca[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
  S.ctx = eglCreateContext(S.dpy, cfg, EGL_NO_CONTEXT, ca);
  if (!eglMakeCurrent(S.dpy, S.surf, S.surf, S.ctx)) return false;
  eglSwapInterval(S.dpy, 1);
  return true;
}

static void termEGL() {
  if (S.dpy == EGL_NO_DISPLAY) return;
  eglMakeCurrent(S.dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
  if (S.ctx != EGL_NO_CONTEXT) eglDestroyContext(S.dpy, S.ctx);
  if (S.surf != EGL_NO_SURFACE) eglDestroySurface(S.dpy, S.surf);
  eglTerminate(S.dpy);
  S.dpy = EGL_NO_DISPLAY; S.ctx = EGL_NO_CONTEXT; S.surf = EGL_NO_SURFACE;
}

static void onCmd(android_app* app, int32_t cmd) {
  if (cmd == APP_CMD_INIT_WINDOW) {
    if (app->window && initEGL(app->window)) {
      eglQuerySurface(S.dpy, S.surf, EGL_WIDTH, &S.w);
      eglQuerySurface(S.dpy, S.surf, EGL_HEIGHT, &S.h);
      if (S.ren.init()) {
        loadScene(app->activity->assetManager, "game.txt", S.scene);
        // defaults come from game.txt, saved settings (if any) win
        S.def = Settings();
        S.def.sunElev = S.scene.sunElev;
        S.def.sunAz = S.scene.sunAz;
        std::string path = std::string(app->activity->internalDataPath) + "/settings.txt";
        S.set = S.def;
        loadSettings(path, S.set);
        if (!S.spawned) {  // PlayerScript decides where you start
          S.cam.x = S.scene.player.spawn[0];
          S.cam.y = S.scene.player.spawn[1] + 1.6f;
          S.cam.z = S.scene.player.spawn[2];
          S.spawned = true;
        }
        S.ui.def = S.def;
        S.ui.savePath = path;
        S.ui.init();
        S.active = true;
      }
    }
  } else if (cmd == APP_CMD_TERM_WINDOW) {
    S.active = false;
    termEGL();
  }
}

static int32_t onInput(android_app*, AInputEvent* e) {
  if (AInputEvent_getType(e) != AINPUT_EVENT_TYPE_MOTION) return 0;
  int32_t a = AMotionEvent_getAction(e);
  int act = a & AMOTION_EVENT_ACTION_MASK;
  int idx = (a & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT;

  if (act == AMOTION_EVENT_ACTION_DOWN || act == AMOTION_EVENT_ACTION_POINTER_DOWN) {
    int id = AMotionEvent_getPointerId(e, idx);
    float x = AMotionEvent_getX(e, idx), y = AMotionEvent_getY(e, idx);
    if (S.ui.down(id, x, y)) return 1;  // touch landed on the UI
    Touch t; t.id = id; t.sx = t.x = x; t.sy = t.y = y;
    if (x < S.w / 2.f && S.mt.id < 0) S.mt = t;
    else if (S.lt.id < 0) S.lt = t;
  } else if (act == AMOTION_EVENT_ACTION_MOVE) {
    size_t n = AMotionEvent_getPointerCount(e);
    for (size_t i = 0; i < n; i++) {
      int id = AMotionEvent_getPointerId(e, i);
      float x = AMotionEvent_getX(e, i), y = AMotionEvent_getY(e, i);
      S.ui.move(id, x, y);
      if (id == S.mt.id) { S.mt.x = x; S.mt.y = y; }
      else if (id == S.lt.id) {
        S.cam.yaw -= (x - S.lt.x) * 0.005f;
        S.cam.pitch -= (y - S.lt.y) * 0.005f;
        if (S.cam.pitch > 1.4f) S.cam.pitch = 1.4f;
        if (S.cam.pitch < -1.4f) S.cam.pitch = -1.4f;
        S.lt.x = x; S.lt.y = y;
      }
    }
  } else if (act == AMOTION_EVENT_ACTION_CANCEL) {
    S.ui.cancel();
    S.mt.id = -1; S.lt.id = -1;
  } else if (act == AMOTION_EVENT_ACTION_UP || act == AMOTION_EVENT_ACTION_POINTER_UP) {
    int id = AMotionEvent_getPointerId(e, idx);
    S.ui.up(id);
    if (id == S.mt.id) S.mt.id = -1;
    if (id == S.lt.id) S.lt.id = -1;
  }
  return 1;
}

void android_main(android_app* app) {
  app->onAppCmd = onCmd;
  app->onInputEvent = onInput;
  auto last = std::chrono::steady_clock::now();

  while (true) {
    int events;
    android_poll_source* src = nullptr;
    while (ALooper_pollOnce(S.active ? 0 : -1, nullptr, &events, (void**)&src) >= 0) {
      if (src) src->process(app, src);
      src = nullptr;
    }
    if (app->destroyRequested) { termEGL(); return; }
    if (!S.active) continue;

    auto now = std::chrono::steady_clock::now();
    float dt = std::chrono::duration<float>(now - last).count();
    last = now;
    if (dt > 0.1f) dt = 0.1f;
    if (dt > 0.0001f) S.fps = S.fps * 0.95f + (1.f / dt) * 0.05f;

    eglQuerySurface(S.dpy, S.surf, EGL_WIDTH, &S.w);
    eglQuerySurface(S.dpy, S.surf, EGL_HEIGHT, &S.h);

    float mx = 0, my = 0;
    if (S.mt.id >= 0) {
      float R = 44.f * UI::fsFor(S.w, S.h);
      mx = (S.mt.x - S.mt.sx) / R;
      my = (S.mt.y - S.mt.sy) / R;
      float len = sqrtf(mx * mx + my * my);
      if (len > 1) { mx /= len; my /= len; }
    }
    const float speed = S.scene.player.speed;
    const float PI = 3.14159265f;
    float dx = (cosf(S.cam.yaw) * mx + sinf(S.cam.yaw) * my) * speed * dt;
    float dz = (-sinf(S.cam.yaw) * mx + cosf(S.cam.yaw) * my) * speed * dt;
    stepPlayer(S.cam, S.player, S.scene, dx, dz, dt, S.ui.jumpHeld, S.scene.player.jump);

    // turn the capsule toward where it is walking
    if (dx * dx + dz * dz > 1e-8f) {
      float diff = atan2f(-dx, -dz) - S.face;
      while (diff > PI) diff -= 2 * PI;
      while (diff < -PI) diff += 2 * PI;
      S.face += diff * std::min(1.f, 12.f * dt);
    }
    PlayerPose pose;
    pose.visible = S.scene.player.third;
    pose.x = S.cam.x; pose.y = S.cam.y - 1.6f; pose.z = S.cam.z; pose.yaw = S.face;

    // third person: camera floats behind the capsule
    Camera view = S.cam;
    if (S.scene.player.third) {
      float cp = cosf(S.cam.pitch), sp = sinf(S.cam.pitch);
      float fx = -sinf(S.cam.yaw) * cp, fy = sp, fz = -cosf(S.cam.yaw) * cp;
      float d = S.scene.player.camDist;
      view.x = S.cam.x - fx * d;
      view.y = std::max(0.3f, S.cam.y - 0.4f - fy * d);
      view.z = S.cam.z - fz * d;
    }

    S.ren.draw(S.scene, view, S.w, S.h, S.set, pose);
    StickView sv;
    sv.on = S.mt.id >= 0;
    sv.sx = S.mt.sx; sv.sy = S.mt.sy; sv.x = S.mt.x; sv.y = S.mt.y;
    S.ui.frame(S.set, S.w, S.h, S.fps, sv);
    eglSwapBuffers(S.dpy, S.surf);
  }
}
