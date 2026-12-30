#include <android_native_app_glue.h>
#include <android/window.h>
#include <android/log.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <algorithm>
#include <chrono>
#include <mutex>
#include <cmath>
#include <cstdio>
#include <unistd.h>
#include "engine.h"

#ifndef EGL_OPENGL_ES3_BIT
#define EGL_OPENGL_ES3_BIT 0x40
#endif

struct Touch { int id = -1; float sx = 0, sy = 0, x = 0, y = 0; long long ms = 0; bool mouse = false; };
enum { EV_CLICK, EV_LEFT, EV_RIGHT };
struct InEv { int type; float x, y; };

static long long nowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct State {
  EGLDisplay dpy = EGL_NO_DISPLAY;
  EGLSurface surf = EGL_NO_SURFACE;
  EGLContext ctx = EGL_NO_CONTEXT;
  bool active = false;
  int w = 1, h = 1;
  Camera cam;    // the player's eye
  Camera fcam;   // free camera used by the editor
  Scene scene;
  Renderer ren;
  UI ui;
  Player player;
  Settings set, def;
  AAssetManager* am = nullptr;
  android_app* app = nullptr;
  std::string rootDir, activeExpId, levelPath, savedScene;
  bool loaded = false, wasEdit = false;
  std::vector<Obj> snap;   // blocks as they were when PLAY started (scripts change them while playing)
  float time = 0;
  float face = 0, fps = 60;
  float inset[4] = {0, 0, 0, 0};   // left, top, right, bottom safe margins
  int insetTimer = 0;
  float vx = 0, vy = 0, vw = 1, vh = 1;   // the Scene view on screen
  bool isFull = false;           // status bar hidden right now
  Camera lastView;                 // what the player saw last frame (for clicking on blocks)
  std::vector<InEv> evs;           // taps and mouse clicks waiting to be handled
  bool mouseOn = false;
  float mouseX = 0, mouseY = 0;
  int prevMouseHover = -1, prevFingerHover = -1;
  Touch mt, lt;  // move (left half) and look / drag (right half)
  std::vector<std::string> errToasts;   // ZyoSlash+ errors already logged to Console, waiting to show as toasts
  // editor
  int sel = -1, dragAxis = -1, colorIdx = 0;
  float dragT0 = 0, dragC[3] = {0, 0, 0}, dragPos[3] = {0, 0, 0}, dragScl[3] = {1, 1, 1};
};
static State S;

// a ray from a touch point: measured inside the Scene view
static Ray rayAt(const Camera& c, float x, float y) {
  return makeRay(c, std::max(1, (int)S.vw), std::max(1, (int)S.vh), x - S.vx, y - S.vy);
}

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

// ---------------- editor helpers ----------------
static bool hasSel() { return S.sel >= 0 && S.sel < (int)S.scene.objs.size(); }   // a block
static bool playerSel() { return S.sel == -2; }                                      // the test player
static bool anySel() { return hasSel() || playerSel(); }

// middle of whatever is selected (the player is selected at its spawn point)
static void selCenter(float* c) {
  if (playerSel()) {
    const float* sp = S.scene.player.spawn;
    c[0] = sp[0]; c[1] = sp[1] + 0.9f; c[2] = sp[2];
  } else if (hasSel()) {
    const Obj& o = S.scene.objs[S.sel];
    c[0] = o.pos[0]; c[1] = o.pos[1] + o.scl[1] * 0.5f; c[2] = o.pos[2];
  }
}

static std::string uniqName(const std::string& base) {
  for (int n = 1;; n++) {
    std::string s = base + std::to_string(n);
    bool used = false;
    for (const Obj& o : S.scene.objs) if (o.name == s) used = true;
    if (!used) return s;
  }
}

// finger went down: is it on one of the gizmo arrows?
static void tryStartDrag(float x, float y) {
  S.dragAxis = -1;
  if (!anySel()) return;
  float c[3];
  selCenter(c);
  float len, th;
  gizmoSize(S.fcam, c, &len, &th);
  Ray r = rayAt(S.fcam, x, y);
  int a = pickAxis(c, len, th, r);
  if (a < 0) return;
  bool ok;
  float t = axisParam(c, a, r, &ok);
  if (!ok) return;
  S.dragAxis = a;
  S.dragT0 = t;
  for (int i = 0; i < 3; i++) {
    S.dragC[i] = c[i];
    if (playerSel()) { S.dragPos[i] = S.scene.player.spawn[i]; S.dragScl[i] = 1; }
    else { S.dragPos[i] = S.scene.objs[S.sel].pos[i]; S.dragScl[i] = S.scene.objs[S.sel].scl[i]; }
  }
}

static void applyDrag(float x, float y) {
  if (!anySel() || S.dragAxis < 0) return;
  Ray r = rayAt(S.fcam, x, y);
  bool ok;
  float t = axisParam(S.dragC, S.dragAxis, r, &ok);
  if (!ok) return;
  float d = t - S.dragT0;
  int a = S.dragAxis;
  if (playerSel()) {   // moves the spawn point
    S.scene.player.spawn[a] = roundf((S.dragPos[a] + d) * 10.f) / 10.f;
    return;
  }
  Obj& o = S.scene.objs[S.sel];
  if (S.ui.tool == 0) {
    o.pos[a] = roundf((S.dragPos[a] + d) * 10.f) / 10.f;
  } else {
    o.scl[a] = std::max(0.1f, roundf((S.dragScl[a] + d * 2.f) * 10.f) / 10.f);
  }
}

// fly the free camera so the selection is in front of it
static void focusSelection() {
  float c[3];
  selCenter(c);
  float size = 1.f;
  if (hasSel()) { const Obj& o = S.scene.objs[S.sel]; size = std::max(o.scl[0], std::max(o.scl[1], o.scl[2])); }
  float d = std::max(4.f, size * 2.5f);
  float cp = cosf(S.fcam.pitch), sp = sinf(S.fcam.pitch);
  S.fcam.x = c[0] + sinf(S.fcam.yaw) * cp * d;
  S.fcam.y = std::max(0.3f, c[1] - sp * d);
  S.fcam.z = c[2] + cosf(S.fcam.yaw) * cp * d;
}

// Drain all queued ZyoSlash+ errors into the Console right away so toasts or reloads never drop them.
static void drainZyoErrors(bool queueToast) {
  for (;;) {
    std::string ze = zyoTakeError();
    if (ze.empty()) break;
    S.ui.log(ze, 2);
    if (queueToast && S.errToasts.size() < 16) S.errToasts.push_back(ze);
  }
}

// Load one experience's scene, scripts, and settings in complete isolation from other experiences.
static void loadExperience(const std::string& id) {
  std::string title;
  for (const ExpInfo& e : S.ui.start.items) if (e.id == id) title = e.name;
  if (title.empty()) {
    for (const ExpInfo& e : listExperiences(S.rootDir)) if (e.id == id) title = e.name;
  }
  S.activeExpId = id;
  S.ui.expTitle = title;
  S.levelPath = expLevelPath(S.rootDir, id);
  S.ui.savePath = expSettingsPath(S.rootDir, id);
  std::string scrDir = expScriptsDir(S.rootDir, id);
  setScriptFallbackAssets(false);
  setUserScriptDir(scrDir);

  S.ui.ed.useAssets = false;
  S.ui.ed.dir = scrDir;
  S.ui.ed.cfgPath = S.rootDir + "/kb2.cfg";
  S.ui.ed.open = false;
  S.ui.ed.showFiles = false;
  S.ui.ed.showAdd = false;
  S.ui.ed.dirty = false;
  S.ui.ed.fileName.clear();
  S.ui.ed.lines = {""};
  S.ui.ed.cl = S.ui.ed.cc = S.ui.ed.colOff = 0;
  S.ui.ed.scrollY = 0;
  S.ui.ed.errLine = -1;
  S.ui.ed.status.clear();
  S.ui.ed.refreshList();

  std::string modDir = expModelsDir(S.rootDir, id);
  S.ui.modelsDir = modDir;
  S.ui.modelNames = listModels(modDir);
  S.ren.setModelsDir(modDir);

  loadExperienceLevel(S.am, S.levelPath, S.scene);
  S.savedScene = serializeLevel(S.scene);
  reloadZyo(S.am);

  S.def = Settings();
  S.def.sunElev = S.scene.sunElev;
  S.def.sunAz = S.scene.sunAz;
  S.set = S.def;
  loadSettings(S.ui.savePath, S.set);
  S.ui.def = S.def;

  S.sel = -1; S.dragAxis = -1; S.time = 0; S.face = 0;
  S.prevMouseHover = S.prevFingerHover = -1;
  S.evs.clear();
  zyoSetHover(-1);
  S.mt.id = -1; S.lt.id = -1;
  S.cam.x = S.scene.player.spawn[0];
  S.cam.y = S.scene.player.spawn[1] + 1.6f;
  S.cam.z = S.scene.player.spawn[2];
  S.cam.yaw = 0; S.cam.pitch = 0;
  S.fcam.x = S.scene.player.spawn[0];
  S.fcam.y = S.scene.player.spawn[1] + 4.5f;
  S.fcam.z = S.scene.player.spawn[2] + 9.0f;
  S.fcam.yaw = 0; S.fcam.pitch = -0.35f;
  S.snap = S.scene.objs;
  scriptStart(S.scene);
  S.player = Player();

  S.ui.logText.clear(); S.ui.logKind.clear(); S.ui.logCount.clear();
  S.ui.scroll[3] = 0; S.ui.logDirty = false;
  S.errToasts.clear();
  S.ui.toast.clear(); S.ui.toastTime = 0;
  S.ui.edit = true; S.wasEdit = true;
  S.ui.paused = false; S.ui.stepReq = 0;
  S.ui.open = false; S.ui.dropOpen = false; S.ui.exitPrompt = false;
  S.ui.start.activeId = id;
  S.ui.start.open = false;
  S.ui.start.kbReq = 2;

  touchExperience(S.rootDir, id);
  drainZyoErrors(false);   // surface any script parse errors in Console right away
}

// PLAY: scripts reload, the player starts at the spawn point, blocks start as built
static void startPlay(bool fromEdit) {
  S.sel = -1; S.dragAxis = -1;
  S.errToasts.clear();
  if (fromEdit) S.snap = S.scene.objs;      // scripts will move / hide blocks; we put them back when you edit again
  else S.scene.objs = S.snap;               // restarting while playing
  S.cam.x = S.scene.player.spawn[0];
  S.cam.y = S.scene.player.spawn[1] + 1.6f;
  S.cam.z = S.scene.player.spawn[2];
  S.player = Player();
  S.ui.paused = false;
  S.ui.stepReq = 0;
  reloadZyo(S.am);                          // picks up anything you saved in the code editor
  scriptStart(S.scene);
  S.time = 0;
  S.prevMouseHover = S.prevFingerHover = -1;
  S.evs.clear();
  zyoSetHover(-1);
  std::string m;
  zyoStart(S.scene, S.cam, S.player, &m);
  if (!m.empty()) S.ui.notify(m.c_str());
}

static void goToStartScreen() {
  if (!S.activeExpId.empty()) saveSettings(S.ui.savePath, S.set);
  S.ui.exitPrompt = false;
  S.ui.open = false;
  S.ui.dropOpen = false;
  S.mt.id = -1; S.lt.id = -1; S.dragAxis = -1;
  S.ui.start.refresh();
  S.ui.start.open = true;
  S.ui.start.status.clear();
  S.ui.start.statusErr = false;
}

static bool callActivity(android_app* app, const char* method);

static void spawnGlbModel(const std::string& fileName) {
  MeshData md;
  std::string err;
  if (!loadGlb(S.ui.modelsDir + "/" + fileName, md, err)) {
    std::string msg = "GLB " + fileName + ": " + err;
    S.ui.log(msg, 2);
    S.ui.notify("BAD GLB FILE", 3.f, false);
    return;
  }
  float maxDim = std::max(md.size[0], std::max(md.size[1], md.size[2]));
  float fit = maxDim > 6.f ? (6.f / maxDim) : (maxDim < 0.25f ? (1.f / std::max(maxDim, 1e-4f)) : 1.f);
  std::string stem = fileName;
  size_t dot = stem.rfind('.');
  if (dot != std::string::npos) stem = stem.substr(0, dot);
  if (stem.empty()) stem = "model";

  Obj o;
  o.type = "glb:" + fileName;
  o.name = uniqName(stem);
  o.pos[0] = roundf((S.fcam.x - sinf(S.fcam.yaw) * 5.f) * 10.f) / 10.f;
  o.pos[1] = 0.f;
  o.pos[2] = roundf((S.fcam.z - cosf(S.fcam.yaw) * 5.f) * 10.f) / 10.f;
  o.scl[0] = std::max(0.1f, md.size[0] * fit);
  o.scl[1] = std::max(0.1f, md.size[1] * fit);
  o.scl[2] = std::max(0.1f, md.size[2] * fit);
  o.col[0] = o.col[1] = o.col[2] = 1.f;  // white tint keeps baked .glb colors true
  S.scene.objs.push_back(o);
  S.sel = (int)S.scene.objs.size() - 1;
  S.ui.notify(("ADDED " + o.name).c_str());
}

static void handleCmd(int cmd) {
  auto& objs = S.scene.objs;
  if (cmd == CMD_ADD_CUBE || cmd == CMD_ADD_SPHERE) {
    Obj o;
    o.type = cmd == CMD_ADD_CUBE ? "cube" : "sphere";
    o.name = uniqName(o.type);
    o.pos[0] = roundf((S.fcam.x - sinf(S.fcam.yaw) * 5.f) * 10.f) / 10.f;
    o.pos[2] = roundf((S.fcam.z - cosf(S.fcam.yaw) * 5.f) * 10.f) / 10.f;
    const float* c = paletteColor(S.colorIdx++);   // each new block gets the next color
    for (int i = 0; i < 3; i++) o.col[i] = c[i];
    objs.push_back(o);
    S.sel = (int)objs.size() - 1;
    S.ui.notify("ADDED");
  } else if (cmd == CMD_FOCUS && anySel()) {
    focusSelection();
  } else if (cmd == CMD_PLAYER) {
    S.sel = -2;            // pick the test player; the PROPS panel opens with its model / speed / jump
    focusSelection();
  } else if (cmd == CMD_COPY && hasSel()) {
    Obj o = objs[S.sel];
    std::string from = o.name;
    o.name = uniqName(o.type);
    o.pos[0] += 1.f;
    objs.push_back(o);
    copyRules(S.scene, from, o.name);
    S.sel = (int)objs.size() - 1;
    S.ui.notify("COPIED");
  } else if (cmd == CMD_DELETE && hasSel()) {
    removeRules(S.scene, objs[S.sel].name);
    objs.erase(objs.begin() + S.sel);
    S.sel = -1;
    S.ui.notify("DELETED");
  } else if (cmd == CMD_SAVE) {
    bool ok = saveLevel(S.levelPath, S.scene);
    if (ok) {
      S.savedScene = serializeLevel(S.scene);
      if (!S.activeExpId.empty()) touchExperience(S.rootDir, S.activeExpId);
    }
    S.ui.notify(ok ? "SAVED" : "SAVE FAILED");
  } else if (cmd == CMD_REVERT) {
    if (!S.activeExpId.empty()) {
      loadExperienceLevel(S.am, S.levelPath, S.scene);
      S.savedScene = serializeLevel(S.scene);
      S.snap = S.scene.objs;
      scriptStart(S.scene);
      S.sel = -1;
      S.ui.notify("REVERTED");
    } else {
      remove(S.levelPath.c_str());
      loadScene(S.am, "game.txt", S.scene);
      S.savedScene = serializeLevel(S.scene);
      S.sel = -1;
      S.ui.notify("BACK TO game.txt");
    }
  } else if (cmd == CMD_START_SCREEN) {
    if (!S.activeExpId.empty() && serializeLevel(S.scene) != S.savedScene) {
      S.ui.open = false;
      S.ui.dropOpen = false;
      S.ui.exitPrompt = true;
    } else {
      goToStartScreen();
    }
  } else if (cmd == CMD_EXIT_SAVE) {
    if (saveLevel(S.levelPath, S.scene)) {
      S.savedScene = serializeLevel(S.scene);
      if (!S.activeExpId.empty()) touchExperience(S.rootDir, S.activeExpId);
      goToStartScreen();
    } else {
      S.ui.exitPrompt = false;
      S.ui.log("SAVE FAILED - could not save level.txt", 2);
      S.ui.notify("SAVE FAILED", 4.f, false);
    }
  } else if (cmd == CMD_EXIT_DISCARD) {
    goToStartScreen();
  } else if (cmd == CMD_IMPORT) {
    if (S.activeExpId.empty()) S.ui.notify("OPEN AN EXPERIENCE FIRST");
    else if (!callActivity(S.app, "openImportPicker")) S.ui.notify("IMPORT UNAVAILABLE");
  } else if (cmd == CMD_SPAWN_MODEL) {
    if (!S.ui.spawnModel.empty()) {
      spawnGlbModel(S.ui.spawnModel);
      S.ui.spawnModel.clear();
    }
  }
}

// ---------------- app glue ----------------
static void onCmd(android_app* app, int32_t cmd) {
  if (cmd == APP_CMD_INIT_WINDOW) {
    if (app->window && initEGL(app->window)) {
      eglQuerySurface(S.dpy, S.surf, EGL_WIDTH, &S.w);
      eglQuerySurface(S.dpy, S.surf, EGL_HEIGHT, &S.h);
      if (S.ren.init()) {
        S.am = app->activity->assetManager;
        if (!S.loaded) {  // only once, so unsaved edits survive leaving the app
          S.rootDir = std::string(app->activity->internalDataPath);
          migrateLegacyProject(S.am, S.rootDir);   // move the old single project safely into experiences/
          S.ui.ed.am = S.am;
          S.ui.ed.cfgPath = S.rootDir + "/kb2.cfg";
          S.ui.ed.useAssets = false;
          S.ui.start.rootDir = S.rootDir;
          S.ui.start.refresh();
          S.ui.start.open = true;
          S.ui.edit = true;
          S.wasEdit = true;
          S.def = Settings();
          S.set = S.def;
          S.ui.def = S.def;
          S.loaded = true;
        }
        S.ui.init();
        S.active = true;
      }
    }
  } else if (cmd == APP_CMD_TERM_WINDOW) {
    S.active = false;
    termEGL();
  }
}

static Camera& lookCam() { return S.ui.edit ? S.fcam : S.cam; }

// The NDK can't tell us which character a key makes, so ask Android's own KeyEvent class
static int unicodeFromKey(android_app* app, int action, int code, int meta) {
  JavaVM* vm = app->activity->vm;
  JNIEnv* env = nullptr;
  if (vm->GetEnv((void**)&env, JNI_VERSION_1_6) == JNI_EDETACHED) vm->AttachCurrentThread(&env, nullptr);
  if (!env) return 0;
  int u = 0;
  jclass kc = env->FindClass("android/view/KeyEvent");
  if (kc) {
    jmethodID ctor = env->GetMethodID(kc, "<init>", "(II)V");
    jmethodID gu = env->GetMethodID(kc, "getUnicodeChar", "(I)I");
    if (ctor && gu) {
      jobject ev = env->NewObject(kc, ctor, action, code);
      if (ev) { u = env->CallIntMethod(ev, gu, meta); env->DeleteLocalRef(ev); }
    }
    env->DeleteLocalRef(kc);
  }
  if (env->ExceptionCheck()) env->ExceptionClear();
  return u;
}

// How tall is the phone's status bar (and camera notch)? Our menus always start below it.
static float systemTopInset(android_app* app) {
  JavaVM* vm = app->activity->vm;
  JNIEnv* env = nullptr;
  if (vm->GetEnv((void**)&env, JNI_VERSION_1_6) == JNI_EDETACHED) vm->AttachCurrentThread(&env, nullptr);
  if (!env) return 0;
  jobject act = app->activity->clazz;
  int statusH = 0;
  jclass actCls = env->GetObjectClass(act);
  if (!actCls) return 0;
  jmethodID getRes = env->GetMethodID(actCls, "getResources", "()Landroid/content/res/Resources;");
  jobject res = getRes ? env->CallObjectMethod(act, getRes) : nullptr;
  if (res) {
    jclass resCls = env->GetObjectClass(res);
    jmethodID getId = env->GetMethodID(resCls, "getIdentifier", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)I");
    jmethodID getPx = env->GetMethodID(resCls, "getDimensionPixelSize", "(I)I");
    jstring n = env->NewStringUTF("status_bar_height"), t = env->NewStringUTF("dimen"), p = env->NewStringUTF("android");
    if (getId && getPx) {
      int id = env->CallIntMethod(res, getId, n, t, p);
      if (id > 0) statusH = env->CallIntMethod(res, getPx, id);
    }
    env->DeleteLocalRef(n); env->DeleteLocalRef(t); env->DeleteLocalRef(p);
    env->DeleteLocalRef(resCls); env->DeleteLocalRef(res);
  }
  env->DeleteLocalRef(actCls);
  if (env->ExceptionCheck()) env->ExceptionClear();
  return (float)statusH;
}

// Safe margins in pixels: status / navigation bars that are showing right now, plus the camera notch
static bool systemInsets(android_app* app, float* out) {
  out[0] = out[1] = out[2] = out[3] = 0;
  JavaVM* vm = app->activity->vm;
  JNIEnv* env = nullptr;
  if (vm->GetEnv((void**)&env, JNI_VERSION_1_6) == JNI_EDETACHED) vm->AttachCurrentThread(&env, nullptr);
  if (!env) return false;
  bool ok = false;
  auto method = [&](jclass c, const char* name, const char* sig) {
    jmethodID m = c ? env->GetMethodID(c, name, sig) : nullptr;
    if (env->ExceptionCheck()) env->ExceptionClear();   // older Android: that method does not exist
    return m;
  };
  jobject act = app->activity->clazz;
  jclass actCls = env->GetObjectClass(act);
  jmethodID getWin = method(actCls, "getWindow", "()Landroid/view/Window;");
  jobject win = getWin ? env->CallObjectMethod(act, getWin) : nullptr;
  jclass winCls = win ? env->GetObjectClass(win) : nullptr;
  jmethodID getDecor = method(winCls, "getDecorView", "()Landroid/view/View;");
  jobject decor = getDecor ? env->CallObjectMethod(win, getDecor) : nullptr;
  jclass viewCls = decor ? env->GetObjectClass(decor) : nullptr;
  jmethodID getIns = method(viewCls, "getRootWindowInsets", "()Landroid/view/WindowInsets;");
  jobject ins = getIns ? env->CallObjectMethod(decor, getIns) : nullptr;
  if (ins) {
    ok = true;
    jclass insCls = env->GetObjectClass(ins);
    static const char* BAR[4] = {"getSystemWindowInsetLeft", "getSystemWindowInsetTop", "getSystemWindowInsetRight", "getSystemWindowInsetBottom"};
    for (int i = 0; i < 4; i++) {
      jmethodID m = method(insCls, BAR[i], "()I");
      if (m) out[i] = (float)env->CallIntMethod(ins, m);
    }
    jmethodID getCut = method(insCls, "getDisplayCutout", "()Landroid/view/DisplayCutout;");
    jobject cut = getCut ? env->CallObjectMethod(ins, getCut) : nullptr;
    if (cut) {
      jclass cutCls = env->GetObjectClass(cut);
      static const char* NOTCH[4] = {"getSafeInsetLeft", "getSafeInsetTop", "getSafeInsetRight", "getSafeInsetBottom"};
      for (int i = 0; i < 4; i++) {
        jmethodID m = method(cutCls, NOTCH[i], "()I");
        if (m) out[i] = std::max(out[i], (float)env->CallIntMethod(cut, m));
      }
      env->DeleteLocalRef(cutCls); env->DeleteLocalRef(cut);
    }
    env->DeleteLocalRef(insCls); env->DeleteLocalRef(ins);
  }
  if (viewCls) env->DeleteLocalRef(viewCls);
  if (decor) env->DeleteLocalRef(decor);
  if (winCls) env->DeleteLocalRef(winCls);
  if (win) env->DeleteLocalRef(win);
  if (actCls) env->DeleteLocalRef(actCls);
  if (env->ExceptionCheck()) env->ExceptionClear();
  return ok;
}

// Text typed on the phone's keyboard arrives from Java (MinityActivity) on another thread
static std::mutex g_textMx;
static std::string g_typed;

extern "C" JNIEXPORT void JNICALL Java_com_minity_engine_MinityActivity_nativeOnText(JNIEnv* env, jclass, jstring s) {
  if (!s) return;
  const char* c = env->GetStringUTFChars(s, nullptr);
  if (!c) return;
  { std::lock_guard<std::mutex> lock(g_textMx); g_typed += c; }
  env->ReleaseStringUTFChars(s, c);
}

struct PendingImport { std::string kind, srcPath, name; };
static std::mutex g_impMx;
static std::vector<PendingImport> g_impFiles;
static bool g_impDone = false;
static std::string g_impErr;

extern "C" JNIEXPORT void JNICALL Java_com_minity_engine_MinityActivity_nativeOnImportFile(
    JNIEnv* env, jclass, jstring kind, jstring srcPath, jstring displayName) {
  auto jstr = [&](jstring js) {
    if (!js) return std::string();
    const char* c = env->GetStringUTFChars(js, nullptr);
    if (!c) return std::string();
    std::string r(c);
    env->ReleaseStringUTFChars(js, c);
    return r;
  };
  PendingImport pi{jstr(kind), jstr(srcPath), jstr(displayName)};
  std::lock_guard<std::mutex> lock(g_impMx);
  g_impFiles.push_back(std::move(pi));
}

extern "C" JNIEXPORT void JNICALL Java_com_minity_engine_MinityActivity_nativeOnImportDone(
    JNIEnv* env, jclass, jint, jstring err) {
  std::string msg;
  if (err) {
    const char* c = env->GetStringUTFChars(err, nullptr);
    if (c) { msg = c; env->ReleaseStringUTFChars(err, c); }
  }
  std::lock_guard<std::mutex> lock(g_impMx);
  g_impDone = true;
  if (!msg.empty()) g_impErr = msg;
}

static void processPendingImports() {
  std::vector<PendingImport> batch;
  bool done = false;
  std::string err;
  {
    std::lock_guard<std::mutex> lock(g_impMx);
    if (g_impFiles.empty() && !g_impDone) return;
    batch.swap(g_impFiles);
    done = g_impDone;
    g_impDone = false;
    err.swap(g_impErr);
  }
  int glbOk = 0, zyoOk = 0;
  std::string firstGlb;
  for (const PendingImport& pi : batch) {
    if (S.activeExpId.empty()) { unlink(pi.srcPath.c_str()); continue; }
    std::string outName;
    if (pi.kind == "glb") {
      MeshData md;
      std::string gerr;
      if (!loadGlb(pi.srcPath, md, gerr)) {
        S.ui.log("IMPORT FAILED " + pi.name + ": " + gerr, 2);
      } else if (importAssetFile(pi.srcPath, S.ui.modelsDir, pi.name, outName)) {
        glbOk++;
        if (firstGlb.empty()) firstGlb = outName;
      } else {
        S.ui.log("IMPORT FAILED " + pi.name + ": could not save file", 2);
      }
    } else if (pi.kind == "model") {
      std::string converted = pi.srcPath + ".converted.glb";
      std::string merr;
      size_t dot = pi.name.rfind('.');
      std::string glbName = (dot == std::string::npos ? pi.name : pi.name.substr(0, dot)) + ".glb";
      if (convertModelToGlb(pi.srcPath, converted, merr)) {
        if (importAssetFile(converted, S.ui.modelsDir, glbName, outName)) {
          glbOk++;
          if (firstGlb.empty()) firstGlb = outName;
        } else S.ui.log("IMPORT FAILED " + pi.name + ": could not save converted model", 2);
      } else S.ui.log("IMPORT FAILED " + pi.name + ": " + merr, 2);
      unlink(converted.c_str());
    } else if (pi.kind == "zyo") {
      if (importAssetFile(pi.srcPath, expScriptsDir(S.rootDir, S.activeExpId), pi.name, outName)) {
        zyoOk++;
      } else {
        S.ui.log("IMPORT FAILED " + pi.name + ": could not save script", 2);
      }
    }
    unlink(pi.srcPath.c_str());
  }
  if (glbOk > 0 || zyoOk > 0) {
    S.ui.modelNames = listModels(S.ui.modelsDir);
    S.ui.ed.refreshList();
    if (zyoOk > 0) { reloadZyo(S.am); drainZyoErrors(false); }
    S.ui.bottomTab = 0;
    if (S.ui.sheet) S.ui.sheetTab = 2;
    if (!firstGlb.empty()) spawnGlbModel(firstGlb);
    std::string summary = "IMPORTED";
    if (glbOk > 0) summary += " " + std::to_string(glbOk) + " GLB";
    if (zyoOk > 0) summary += (glbOk > 0 ? "," : "") + std::string(" ") + std::to_string(zyoOk) + " ZYO";
    S.ui.notify(summary.c_str(), 3.f);
  }
  if (done && !err.empty()) {
    S.ui.log(err, 2);
    S.ui.notify(err.c_str(), 4.f, false);
  }
}

// ask MinityActivity to show / hide the phone's keyboard; false if that did not work
static bool callActivity(android_app* app, const char* method) {
  JavaVM* vm = app->activity->vm;
  JNIEnv* env = nullptr;
  if (vm->GetEnv((void**)&env, JNI_VERSION_1_6) == JNI_EDETACHED) vm->AttachCurrentThread(&env, nullptr);
  if (!env) return false;
  jobject act = app->activity->clazz;
  jclass cls = env->GetObjectClass(act);
  jmethodID m = cls ? env->GetMethodID(cls, method, "()V") : nullptr;
  bool ok = false;
  if (m) { env->CallVoidMethod(act, m); ok = !env->ExceptionCheck(); }
  if (env->ExceptionCheck()) env->ExceptionClear();
  if (cls) env->DeleteLocalRef(cls);
  return ok;
}

// keys from your phone's keyboard (or a bluetooth keyboard) go into the start screen dialogs or code editor
static int32_t onKey(android_app* app, AInputEvent* e) {
  if (S.ui.start.open) {
    StartScreen& st = S.ui.start;
    int code = AKeyEvent_getKeyCode(e), action = AKeyEvent_getAction(e), meta = AKeyEvent_getMetaState(e);
    if (code == AKEYCODE_BACK) {
      if (st.dialog == DLG_NONE && st.activeId.empty()) return 0;  // let Android leave the app
      if (action == AKEY_EVENT_ACTION_UP) st.back();
      return 1;
    }
    if (st.dialog != DLG_NEW && st.dialog != DLG_RENAME) return 0;
    if (action != AKEY_EVENT_ACTION_DOWN) return 1;
    if (code == AKEYCODE_DEL) { st.backspace(); return 1; }
    if (code == AKEYCODE_ENTER || code == AKEYCODE_NUMPAD_ENTER) { st.confirmDialog(); return 1; }
    int u = unicodeFromKey(app, action, code, meta);
    if (u >= 32 && u < 127) { st.typedText(std::string(1, (char)u)); return 1; }
    return 0;
  }
  if (S.ui.exitPrompt) {
    if (AKeyEvent_getKeyCode(e) == AKEYCODE_BACK) {
      if (AKeyEvent_getAction(e) == AKEY_EVENT_ACTION_UP) S.ui.exitPrompt = false;
      return 1;
    }
    return 1;
  }
  if (!S.ui.ed.open) return 0;                 // the game itself does not use the keyboard
  CodeEditor& ed = S.ui.ed;
  int code = AKeyEvent_getKeyCode(e), action = AKeyEvent_getAction(e), meta = AKeyEvent_getMetaState(e);
  if (code == AKEYCODE_BACK) {                 // Back closes the editor instead of quitting the app
    if (action == AKEY_EVENT_ACTION_UP) { CKey k; k.type = K_CLOSE; ed.press(k); }
    return 1;
  }
  if (action != AKEY_EVENT_ACTION_DOWN) return 1;   // a held key repeats as more DOWN events
  if ((meta & AMETA_CTRL_ON) && code == AKEYCODE_S) { CKey k; k.type = K_SAVE; ed.press(k); return 1; }
  if ((meta & AMETA_CTRL_ON) && code == AKEYCODE_R) { CKey k; k.type = K_RUN; ed.press(k); return 1; }
  switch (code) {
    case AKEYCODE_DEL: ed.backspace(); return 1;
    case AKEYCODE_FORWARD_DEL: ed.delForward(); return 1;
    case AKEYCODE_ENTER: case AKEYCODE_NUMPAD_ENTER: ed.enter(); return 1;
    case AKEYCODE_DPAD_LEFT: ed.moveH(-1); return 1;
    case AKEYCODE_DPAD_RIGHT: ed.moveH(1); return 1;
    case AKEYCODE_DPAD_UP: ed.moveV(-1); return 1;
    case AKEYCODE_DPAD_DOWN: ed.moveV(1); return 1;
    case AKEYCODE_TAB: ed.typeStr("    "); return 1;
    case AKEYCODE_MOVE_HOME: ed.cc = 0; ed.follow = true; return 1;
    case AKEYCODE_MOVE_END: ed.cc = (int)ed.lines[ed.cl].size(); ed.follow = true; return 1;
    default: break;
  }
  int u = unicodeFromKey(app, action, code, meta);
  if (u >= 32 && u < 127) { ed.typeStr(std::string(1, (char)u)); return 1; }
  return 0;                                    // volume keys etc. stay with Android
}

static int32_t onInput(android_app* app, AInputEvent* e) {
  if (AInputEvent_getType(e) == AINPUT_EVENT_TYPE_KEY) return onKey(app, e);
  if (AInputEvent_getType(e) != AINPUT_EVENT_TYPE_MOTION) return 0;
  int32_t a = AMotionEvent_getAction(e);
  int act = a & AMOTION_EVENT_ACTION_MASK;
  int idx = (a & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT;

  // a real mouse: remember where the pointer is (that is what MouseHover uses)
  const bool isMouse = (AInputEvent_getSource(e) & AINPUT_SOURCE_MOUSE) == AINPUT_SOURCE_MOUSE;
  if (isMouse) {
    S.mouseX = AMotionEvent_getX(e, 0);
    S.mouseY = AMotionEvent_getY(e, 0);
    if (act == AMOTION_EVENT_ACTION_HOVER_EXIT) { S.mouseOn = false; return 1; }
    S.mouseOn = true;
    if (act == AMOTION_EVENT_ACTION_HOVER_MOVE || act == AMOTION_EVENT_ACTION_HOVER_ENTER) return 1;
  }

  if (act == AMOTION_EVENT_ACTION_DOWN || act == AMOTION_EVENT_ACTION_POINTER_DOWN) {
    int id = AMotionEvent_getPointerId(e, idx);
    float x = AMotionEvent_getX(e, idx), y = AMotionEvent_getY(e, idx);
    if (S.ui.down(id, x, y)) return 1;  // touch landed on the UI
    if (isMouse && !S.ui.edit && !S.ui.ed.open) {   // mouse buttons: left / right click on a block
      bool right = (AMotionEvent_getButtonState(e) & AMOTION_EVENT_BUTTON_SECONDARY) != 0;
      S.evs.push_back({right ? EV_RIGHT : EV_LEFT, x, y});
      if (right) return 1;                          // a right click does not start moving or looking
    }
    if (x < S.vx || x > S.vx + S.vw || y < S.vy || y > S.vy + S.vh) return 1;   // outside the Scene view
    Touch t; t.id = id; t.sx = t.x = x; t.sy = t.y = y; t.ms = nowMs(); t.mouse = isMouse;
    if (x < S.vx + S.vw / 2.f && S.mt.id < 0) S.mt = t;
    else if (S.lt.id < 0) {
      S.lt = t;
      if (S.ui.edit) tryStartDrag(x, y);  // grabbed a gizmo arrow?
    }
  } else if (act == AMOTION_EVENT_ACTION_MOVE) {
    size_t n = AMotionEvent_getPointerCount(e);
    for (size_t i = 0; i < n; i++) {
      int id = AMotionEvent_getPointerId(e, i);
      float x = AMotionEvent_getX(e, i), y = AMotionEvent_getY(e, i);
      S.ui.move(id, x, y);
      if (id == S.mt.id) { S.mt.x = x; S.mt.y = y; }
      else if (id == S.lt.id) {
        if (S.dragAxis >= 0) {
          applyDrag(x, y);
        } else {
          Camera& c = lookCam();
          c.yaw -= (x - S.lt.x) * 0.005f;
          c.pitch -= (y - S.lt.y) * 0.005f;
          if (c.pitch > 1.4f) c.pitch = 1.4f;
          if (c.pitch < -1.4f) c.pitch = -1.4f;
        }
        S.lt.x = x; S.lt.y = y;
      }
    }
  } else if (act == AMOTION_EVENT_ACTION_CANCEL) {
    S.ui.cancel();
    S.mt.id = -1; S.lt.id = -1; S.dragAxis = -1;
  } else if (act == AMOTION_EVENT_ACTION_UP || act == AMOTION_EVENT_ACTION_POINTER_UP) {
    int id = AMotionEvent_getPointerId(e, idx);
    S.ui.up(id);
    if (id == S.mt.id) S.mt.id = -1;
    if (id == S.lt.id) {
      // a quick tap in edit mode selects the block under your finger
      bool tap = S.ui.edit && S.dragAxis < 0 &&
                 hypotf(S.lt.x - S.lt.sx, S.lt.y - S.lt.sy) < 12.f && nowMs() - S.lt.ms < 350;
      if (tap) S.sel = pickObject(S.scene, rayAt(S.fcam, S.lt.x, S.lt.y));
      // playing: a quick finger tap on a block is a Clicked
      bool tapPlay = !S.ui.edit && !S.ui.ed.open && !S.lt.mouse && S.dragAxis < 0 &&
                     hypotf(S.lt.x - S.lt.sx, S.lt.y - S.lt.sy) < 12.f && nowMs() - S.lt.ms < 350;
      if (tapPlay) S.evs.push_back({EV_CLICK, S.lt.x, S.lt.y});
      S.dragAxis = -1;
      S.lt.id = -1;
    }
  }
  return 1;
}

void android_main(android_app* app) {
  S.app = app;
  app->onAppCmd = onCmd;
  app->onInputEvent = onInput;
  auto last = std::chrono::steady_clock::now();
  const float PI = 3.14159265f;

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
    // The phone's status bar is hidden while you play (STATUS BAR in settings), and whenever the UI is hidden.
    // The code editor and start-screen name dialogs bring it back so the keyboard can shrink the window.
    bool startKb = S.ui.start.open && (S.ui.start.dialog == DLG_NEW || S.ui.start.dialog == DLG_RENAME);
    bool wantFull = (S.set.hideStatus != 0 || S.set.hideHud != 0) && !S.ui.ed.open && !startKb;
    if (wantFull != S.isFull) {
      S.isFull = wantFull;
      ANativeActivity_setWindowFlags(S.app->activity, wantFull ? AWINDOW_FLAG_FULLSCREEN : 0, wantFull ? 0 : AWINDOW_FLAG_FULLSCREEN);
      S.insetTimer = 0;
    }
    if (S.insetTimer-- <= 0) {   // re-check about once a second (rotation, status bar changes)
      if (!systemInsets(S.app, S.inset)) {   // could not ask: at least stay below the status bar
        S.inset[0] = S.inset[2] = S.inset[3] = 0;
        S.inset[1] = S.isFull ? 0.f : systemTopInset(S.app);
      }
      S.insetTimer = 30;
    }
    for (int i = 0; i < 4; i++) S.ui.inset[i] = S.inset[i];

    auto applyKbReq = [&](int& req) {
      if (!req) return;
      bool show = req == 1;
      if (!callActivity(S.app, show ? "showKeyboard" : "hideKeyboard")) {   // fallback to the old Android call
        if (show) ANativeActivity_showSoftInput(S.app->activity, ANATIVEACTIVITY_SHOW_SOFT_INPUT_FORCED);
        else ANativeActivity_hideSoftInput(S.app->activity, 0);
      }
      req = 0;
    };
    if (S.ui.start.cmd == ST_OPEN) {
      S.ui.start.cmd = ST_NONE;
      if (!S.ui.start.openId.empty()) loadExperience(S.ui.start.openId);
    }
    if (S.ui.cmd) { handleCmd(S.ui.cmd); S.ui.cmd = CMD_NONE; }
    processPendingImports();
    applyKbReq(S.ui.start.kbReq);
    applyKbReq(S.ui.ed.kbReq);
    {   // what you typed on the phone keyboard goes into the active text box
      std::string typed;
      { std::lock_guard<std::mutex> lock(g_textMx); typed.swap(g_typed); }
      if (!typed.empty()) {
        if (S.ui.start.open) S.ui.start.typedText(typed);
        else if (S.ui.ed.open) S.ui.ed.typedText(typed);
      }
    }
    if (S.ui.start.open) {   // skip 3D scene & play loop while the start screen is visible
      glBindFramebuffer(GL_FRAMEBUFFER, 0);
      glViewport(0, 0, S.w, S.h);
      glClearColor(0.157f, 0.157f, 0.157f, 1.f);
      glClear(GL_COLOR_BUFFER_BIT);
      StickView sv;
      S.ui.frame(S.set, S.scene, S.sel, S.w, S.h, S.fps, sv);
      eglSwapBuffers(S.dpy, S.surf);
      continue;
    }
    if (S.ui.ed.cmd == ED_RUN) {   // RUN in the code editor: load the scripts, then play
      S.ui.ed.cmd = ED_NONE;
      S.errToasts.clear();
      reloadZyo(S.am);
      std::string pe = zyoPeekError();
      if (!pe.empty()) {
        S.ui.ed.setError(pe);          // stay in the editor and show which line is wrong
        drainZyoErrors(false);         // log all load errors to Console without popping a toast over the editor
      } else {
        S.ui.ed.open = false;
        if (S.ui.edit) S.ui.edit = false;   // the normal edit -> play step starts the game
        else startPlay(false);
      }
    }
    if (S.sel >= (int)S.scene.objs.size() || S.sel < -2) S.sel = -1;
    const bool edit = S.ui.edit;
    S.ui.layout(S.w, S.h, S.set);   // where the Scene view is this frame
    S.vx = S.ui.sceneR.x; S.vy = S.ui.sceneR.y; S.vw = S.ui.sceneR.w; S.vh = S.ui.sceneR.h;

    // joystick -> mx, my  (-1..1)
    float mx = 0, my = 0;
    if (S.mt.id >= 0) {
      float R = 44.f * UI::fsFor(S.w, S.h);
      mx = (S.mt.x - S.mt.sx) / R;
      my = (S.mt.y - S.mt.sy) / R;
      float len = sqrtf(mx * mx + my * my);
      if (len > 1) { mx /= len; my /= len; }
    }

    if (!edit && !S.ui.ed.open && (!S.ui.paused || S.ui.stepReq > 0)) {
      // ---- play: walk, jump, collide ----
      if (S.ui.paused) { S.ui.stepReq--; dt = 1.f / 60.f; }   // Step button: exactly one frame
      const float speed = S.scene.player.speed;
      float dx = (cosf(S.cam.yaw) * mx + sinf(S.cam.yaw) * my) * speed * dt;
      float dz = (-sinf(S.cam.yaw) * mx + cosf(S.cam.yaw) * my) * speed * dt;
      S.time += dt;
      std::string msg;

      // ---- clicks and hover (finger or mouse) ----
      auto pickAt = [&](float x, float y) { return pickObject(S.scene, rayAt(S.lastView, x, y)); };
      int mh = S.mouseOn ? pickAt(S.mouseX, S.mouseY) : -1;     // mouse pointer is on this block
      int fh = -1;                                              // finger is held (not dragging) on this block
      if (S.lt.id >= 0 && !S.lt.mouse && hypotf(S.lt.x - S.lt.sx, S.lt.y - S.lt.sy) < 12.f)
        fh = pickAt(S.lt.x, S.lt.y);
      zyoSetHover(mh >= 0 ? mh : fh);                           // the Hover variable
      for (const InEv& ev : S.evs) {
        int hit = pickAt(ev.x, ev.y);
        if (hit >= 0)
          zyoInput(S.scene, S.cam, S.player, ev.type == EV_LEFT ? "leftmouseclicked" : ev.type == EV_RIGHT ? "rightmouseclicked" : "clicked", hit, &msg);
      }
      S.evs.clear();
      if (mh != S.prevMouseHover) {
        if (S.prevMouseHover >= 0) zyoInput(S.scene, S.cam, S.player, "mousehoverend", S.prevMouseHover, &msg);
        S.prevMouseHover = mh;
      }
      if (mh >= 0) zyoInput(S.scene, S.cam, S.player, "mousehover", mh, &msg);
      if (fh != S.prevFingerHover) {
        if (S.prevFingerHover >= 0) zyoInput(S.scene, S.cam, S.player, "hoverend", S.prevFingerHover, &msg);
        S.prevFingerHover = fh;
      }
      if (fh >= 0) zyoInput(S.scene, S.cam, S.player, "hover", fh, &msg);

      scriptMove(S.scene, S.cam, S.time, dt);   // spinners, bobbers, moving platforms
      zyoLoop(S.scene, S.cam, S.player, S.time, dt, &msg);   // ZyoSlash+ GameGetFunction:Loop
      stepPlayer(S.cam, S.player, S.scene, dx, dz, dt, S.ui.hb[0].held, S.scene.player.jump);
      scriptTouch(S.scene, S.cam, S.player, &msg);   // touch rules: jump pads, coins, lava ...
      if (!msg.empty()) S.ui.notify(msg.c_str());
      if (dx * dx + dz * dz > 1e-8f) {  // turn the capsule toward where it walks
        float diff = atan2f(-dx, -dz) - S.face;
        while (diff > PI) diff -= 2 * PI;
        while (diff < -PI) diff += 2 * PI;
        S.face += diff * std::min(1.f, 12.f * dt);
      }
    } else if (!edit && !S.ui.ed.open) {   // paused: the game is frozen
      S.evs.clear();
    } else {   // not playing: nothing is hovered or clicked
      S.prevMouseHover = S.prevFingerHover = -1;
      S.evs.clear();
      zyoSetHover(-1);
    }

    PlayerPose pose;
    pose.yaw = S.face;
    if (edit) {   // editing: the test player is gone, except when you select it to change it
      pose.visible = playerSel();
      pose.x = S.scene.player.spawn[0]; pose.y = S.scene.player.spawn[1]; pose.z = S.scene.player.spawn[2];
    } else {
      pose.visible = S.scene.player.third;
      pose.x = S.cam.x; pose.y = S.cam.y - 1.6f; pose.z = S.cam.z;
    }

    // the camera you see through while playing
    Camera playView = S.cam;
    if (S.scene.player.third) {
      float cp = cosf(S.cam.pitch), sp = sinf(S.cam.pitch);
      float fx = -sinf(S.cam.yaw) * cp, fy = sp, fz = -cosf(S.cam.yaw) * cp;
      float d = S.scene.player.camDist;
      playView.x = S.cam.x - fx * d;
      playView.y = std::max(0.3f, S.cam.y - 0.4f - fy * d);
      playView.z = S.cam.z - fz * d;
    }

    if (edit && !S.wasEdit) {  // free cam starts where you were; blocks go back to how you built them
      S.fcam = playView; S.sel = -1; S.dragAxis = -1;
      S.scene.objs = S.snap;
    }
    if (!edit && S.wasEdit) startPlay(true);   // PLAY: start fresh at the spawn point
    S.wasEdit = edit;

    if (edit && !S.ui.ed.open) {
      // ---- free camera: joystick flies, UP / DOWN buttons climb ----
      float cy = cosf(S.fcam.yaw), sy = sinf(S.fcam.yaw), cp = cosf(S.fcam.pitch), sp = sinf(S.fcam.pitch);
      float fx = -sy * cp, fy = sp, fz = -cy * cp, rx = cy, rz = -sy;
      float spd = 8.f * dt;
      S.fcam.x += (rx * mx - fx * my) * spd;
      S.fcam.y += (-fy * my) * spd;
      S.fcam.z += (rz * mx - fz * my) * spd;
      float climb = (S.ui.hb[0].held ? 1.f : 0.f) - (S.ui.hb[1].held ? 1.f : 0.f);
      S.fcam.y = std::max(0.3f, S.fcam.y + climb * 6.f * dt);
    }

    GizmoView gz;
    if (edit && anySel()) {
      gz.on = true;
      selCenter(gz.pos);
      if (playerSel()) { gz.scl[0] = 0.7f; gz.scl[1] = 1.8f; gz.scl[2] = 0.7f; gz.tool = 0; }
      else {
        const Obj& o = S.scene.objs[S.sel];
        for (int i = 0; i < 3; i++) gz.scl[i] = o.scl[i];
        gz.tool = S.ui.tool;
      }
      gz.active = S.dragAxis;
    }

    S.lastView = playView;
    const float vr[4] = {S.vx, S.vy, S.vw, S.vh};
    const Camera& seen = edit ? S.fcam : playView;
    S.ui.camYaw = seen.yaw; S.ui.camPitch = seen.pitch;   // for the X Y Z compass
    S.ren.draw(S.scene, seen, S.w, S.h, vr, S.set, pose, gz);

    drainZyoErrors(!S.ui.ed.open);
    if (!S.ui.ed.open && S.ui.toastTime <= 0 && !S.errToasts.empty()) {
      S.ui.notify(S.errToasts.front().c_str(), 7.f, false);
      S.errToasts.erase(S.errToasts.begin());
    }

    StickView sv;
    sv.on = S.mt.id >= 0;
    sv.sx = S.mt.sx; sv.sy = S.mt.sy; sv.x = S.mt.x; sv.y = S.mt.y;
    S.ui.frame(S.set, S.scene, S.sel, S.w, S.h, S.fps, sv);
    eglSwapBuffers(S.dpy, S.surf);
  }
}
