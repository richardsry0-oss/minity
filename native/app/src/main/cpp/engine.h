#pragma once
#include <string>
#include <vector>
#include <android/asset_manager.h>

struct Obj {
  std::string name, type;
  float pos[3] = {0, 0, 0};
  float scl[3] = {1, 1, 1};
  float col[3] = {0.8f, 0.8f, 0.8f};
};

// set by PlayerScript.txt ("player ..." and "camera ..." commands)
struct PlayerCfg {
  float speed = 4, jump = 7.5f;
  float col[3] = {1.0f, 0.5f, 0.1f};
  float spawn[3] = {0, 0, 6};
  bool third = true;
  float camDist = 5;
};

struct Scene {
  std::vector<Obj> objs;
  PlayerCfg player;
  float sunElev = 30, sunAz = 160;   // defaults from game.txt ("sun" command)
};

struct Camera { float x = 0, y = 1.6f, z = 6, yaw = 0, pitch = 0; };

// What the Settings panel changes (saved to the phone, survives restarts)
struct Settings {
  int quality = 2;                    // 0 Low, 1 Medium, 2 High, 3 Ultra
  float sunElev = 30, sunAz = 160;
  float sunStr = 1.0f;                // 0..3
  float bright = 1.0f;                // 0.5..2
};

struct Quality { float scale; int shadowSize; int pcf; int spec; };
Quality qualityInfo(int q);

struct Player { float vy = 0; bool ground = true; };
struct PlayerPose { bool visible = false; float x = 0, y = 0, z = 0, yaw = 0; };  // feet position
struct StickView { bool on = false; float sx = 0, sy = 0, x = 0, y = 0; };

// physics.cpp: walk, jump, land on boxes, get blocked by walls
void stepPlayer(Camera& cam, Player& p, const Scene& sc, float dx, float dz, float dt, bool jump, float jumpSpeed);

// scene.cpp
bool loadScene(AAssetManager* am, const char* file, Scene& out);

// ui.cpp
bool loadSettings(const std::string& path, Settings& s);
void saveSettings(const std::string& path, const Settings& s);

// renderer.cpp
unsigned linkProgram(const char* vs, const char* fs);

struct Mesh { unsigned vao = 0, vbo = 0, ibo = 0; int count = 0; };

struct Renderer {
  bool init();
  void draw(const Scene& sc, const Camera& cam, int w, int h, const Settings& st, const PlayerPose& pose);
  void ensureScene(int w, int h);
  void ensureShadow(int size);
  unsigned objProg = 0, skyProg = 0, depthProg = 0, presentProg = 0;
  Mesh cube, sphere, capsule;
  unsigned sceneFbo = 0, sceneTex = 0, sceneDepth = 0;
  int fbW = 0, fbH = 0;
  unsigned shadowFbo = 0, shadowTex = 0;
  int shadowSize = 0;
};

// ui.cpp: tiny touch UI drawn with OpenGL (settings button + panel)
struct UI {
  void init();
  void frame(Settings& s, int w, int h, float fps, const StickView& st);
  static int fsFor(int w, int h);
  bool down(int id, float x, float y);   // true = the UI took this touch
  void move(int id, float x, float y);
  bool up(int id);
  void cancel();

  Settings def;
  std::string savePath;
  bool open = false;

  unsigned prog = 0, vao = 0, vbo = 0, tex = 0;
  int uiId = -1;
  float px = 0, py = 0, qx = 0, qy = 0;
  bool pressed = false, held = false, dirty = false;
  int activeSlider = -1;
  float btnR[4] = {0, 0, 0, 0}, panR[4] = {0, 0, 0, 0};
  Settings* cur = nullptr;
  int jumpId = -1;
  bool jumpHeld = false;
  float jumpC[3] = {0, 0, 0};
  std::vector<float> v;
};
