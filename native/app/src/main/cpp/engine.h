#pragma once
#include <string>
#include <vector>
#include <android/asset_manager.h>

struct Obj {
  std::string name, type;
  float pos[3] = {0, 0, 0};
  float scl[3] = {1, 1, 1};
  float col[3] = {0.8f, 0.8f, 0.8f};
  float rot = 0;                 // spin around Y, degrees (scripts only)
  bool visible = true;           // scripts can hide a block
  bool touching = false;         // player is touching it right now
  float base[3] = {0, 0, 0};     // where it started when PLAY began
  bool parented = true;          // ZyoSlash+: false until  Thing.Parent = World
  bool active() const { return visible && parented; }
};

// one line of script:  on <update|touch> <block> <action> <args...>
struct Rule { std::string event, target, action; std::vector<std::string> args; };

// set by PlayerScript.txt ("player ..." and "camera ..." commands)
struct PlayerCfg {
  float speed = 4, jump = 7.5f;
  float col[3] = {1.0f, 0.5f, 0.1f};
  float spawn[3] = {0, 0, 6};
  bool third = true;
  float camDist = 5;
  int model = 0;              // 0 capsule, 1 block, 2 egg
};

struct Scene {
  std::vector<Obj> objs;
  PlayerCfg player;
  std::vector<Rule> rules;
  float sunElev = 30, sunAz = 160;   // defaults from game.txt ("sun" command)
};

struct Camera { float x = 0, y = 1.6f, z = 6, yaw = 0, pitch = 0; };

// What the Settings panel changes (saved to the phone, survives restarts)
struct Settings {
  int quality = 2;                    // 0 Low, 1 Medium, 2 High, 3 Ultra
  float sunElev = 30, sunAz = 160;
  float sunStr = 1.0f;                // 0..3
  float bright = 1.0f;                // 0.5..2
  int hideHud = 0;                    // 1 = menus hidden (only the small UI button stays)
  int hideStatus = 1;                 // 1 = hide the phone's status bar while playing (like other games)
  float textScale = 1.0f;             // 0.7..1.6 text and button size
};

struct Quality { float scale; int shadowSize; int pcf; int spec; };
Quality qualityInfo(int q);

struct Player { float vy = 0; bool ground = true; };
struct PlayerPose { bool visible = false; float x = 0, y = 0, z = 0, yaw = 0; };  // feet position
struct StickView { bool on = false; float sx = 0, sy = 0, x = 0, y = 0; };

// editor gizmo: where it sits and what it shows
struct GizmoView {
  bool on = false;
  float pos[3] = {0, 0, 0};   // center of the selected block
  float scl[3] = {1, 1, 1};
  int tool = 0;               // 0 move, 1 scale
  int active = -1;            // axis being dragged
};

struct Ray { float o[3]; float d[3]; };

// physics.cpp: walk, jump, land on boxes, get blocked by walls
void stepPlayer(Camera& cam, Player& p, const Scene& sc, float dx, float dz, float dt, bool jump, float jumpSpeed);

// script.cpp: behaviors ("on update ..." / "on touch ...")
void scriptStart(Scene& sc);
void scriptMove(Scene& sc, Camera& cam, float time, float dt);
void scriptTouch(Scene& sc, Camera& cam, Player& pl, std::string* msg);
const char* presetName(int i);
int presetOf(const Scene& sc, const std::string& name);
void setPreset(Scene& sc, const std::string& name, int p);
void removeRules(Scene& sc, const std::string& name);
void copyRules(Scene& sc, const std::string& from, const std::string& to);

// zyo.cpp: ZyoSlash+ scripts (.zyo files)
void zyoClear();
void zyoAdd(const std::string& file, const std::string& text);
void zyoFail(const std::string& file, const std::string& why);
void zyoStart(Scene& sc, Camera& cam, Player& pl, std::string* msg);
void zyoLoop(Scene& sc, Camera& cam, Player& pl, float time, float dt, std::string* msg);
void zyoTouched(Scene& sc, Camera& cam, Player& pl, int objIdx, std::string* msg);
std::string zyoTakeError();
void zyoInput(Scene& sc, Camera& cam, Player& pl, const char* fn, int objIdx, std::string* msg);
void zyoSetHover(int idx);

// scene.cpp
void parseColor(const std::string& s, float* c);
bool loadScene(AAssetManager* am, const char* file, Scene& out);
bool loadLevel(AAssetManager* am, const std::string& path, Scene& out);  // saved editor level

// editor.cpp: picking, gizmo dragging math, saving
Ray makeRay(const Camera& c, int w, int h, float x, float y);
int pickObject(const Scene& sc, const Ray& r);
void gizmoSize(const Camera& c, const float center[3], float* len, float* thresh);
int pickAxis(const float center[3], float len, float thresh, const Ray& r);
float axisParam(const float center[3], int axis, const Ray& r, bool* ok);
bool saveLevel(const std::string& path, const Scene& sc);
const float* paletteColor(int i);

// ui.cpp
bool loadSettings(const std::string& path, Settings& s);
void saveSettings(const std::string& path, const Settings& s);

// renderer.cpp
unsigned linkProgram(const char* vs, const char* fs);

struct Mesh { unsigned vao = 0, vbo = 0, ibo = 0; int count = 0; };

struct Renderer {
  bool init();
  void draw(const Scene& sc, const Camera& cam, int w, int h, const Settings& st,
            const PlayerPose& pose, const GizmoView& gz);
  void ensureScene(int w, int h);
  void ensureShadow(int size);
  unsigned objProg = 0, skyProg = 0, depthProg = 0, presentProg = 0, gizmoProg = 0;
  Mesh cube, sphere, capsule;
  unsigned sceneFbo = 0, sceneTex = 0, sceneDepth = 0;
  int fbW = 0, fbH = 0;
  unsigned shadowFbo = 0, shadowTex = 0;
  int shadowSize = 0;
};

// zyo + script files
std::string zyoPeekError();
void setUserScriptDir(const std::string& dir);
void reloadZyo(AAssetManager* am);

// ui.cpp helpers shared with codeedit.cpp
void uiRect(std::vector<float>& v, float x, float y, float w, float h, const float* c);
void uiText(std::vector<float>& v, float x, float y, const char* s, float fs, const float* c);

// codeedit.cpp: in-app ZyoSlash+ editor
enum { K_CHAR, K_SHIFT, K_BACK, K_ENTER, K_LEFT, K_RIGHT, K_SYM, K_SNIP, K_SAVE, K_RUN, K_CLOSE, K_FILES, K_OPEN, K_DEL, K_NEW, K_ADD, K_ADD_SERVER, K_ADD_CLIENT, K_ADD_TABLE, K_KB };
enum { ED_NONE = 0, ED_RUN = 1 };

struct CKey {
  float x = 0, y = 0, w = 0, h = 0;
  int type = K_CHAR, idx = 0;
  char c = 0;
  std::string text, label;
  float col[4] = {0.24f, 0.25f, 0.3f, 1};
};

struct CodeEditor {
  bool open = false, showFiles = false, dirty = false, shift = false, symbols = false, follow = true;
  bool phoneKb = true;      // use the phone's own keyboard (false = Minity's built-in one)
  bool showAdd = false;     // the "+" menu (insert a ServerScript / ClientScript / ControlTablescript)
  int kbReq = 0;            // 1 = show the phone keyboard, 2 = hide it (main.cpp does it)
  AAssetManager* am = nullptr;
  std::string dir;                       // folder for your scripts (inside the app's storage)
  std::string fileName, status;
  std::vector<std::string> lines = {""};
  int cl = 0, cc = 0, colOff = 0, errLine = -1, cmd = ED_NONE;
  float scrollY = 0;
  std::vector<std::string> fileNames;
  std::vector<char> fileUser;
  std::vector<std::string> fileKind;     // SERVER / CLIENT / TABLE / SCRIPT
  // layout / touch (rebuilt every frame)
  std::vector<CKey> keys;
  float tx = 0, ty = 0, tw = 0, th = 0, lineH = 20, charW = 16, gutter = 64, blink = 0;
  float efs = 2;
  float topInset = 0;                    // pixels under the phone's status bar
  int scrollId = -1, colStart = 0, heldId = -1;
  float downX = 0, downY = 0, scrollStart = 0, heldTime = 0, repeatTime = 0;
  bool moved = false;
  CKey heldKey;

  void refreshList();
  void openFile(const std::string& name);
  void save();
  void newScript(int kind = 0);   // 0 ServerScript, 1 ClientScript, 2 ControlTablescript
  void loadConfig();
  void saveConfig();
  void opened();
  void moveV(int d);
  void delForward();
  void typedText(const std::string& s);   // text from the phone keyboard (\b = backspace, \n = enter)
  void deleteUser(const std::string& name);
  void setError(const std::string& e);
  void typeStr(const std::string& s);
  void enter();
  void backspace();
  void moveH(int d);
  void press(const CKey& k);
  void down(int id, float x, float y);
  void move(int id, float x, float y);
  void up(int id);
  void draw(std::vector<float>& v, int w, int h, float fs, float dt);
};

// ui.cpp: tiny touch UI drawn with OpenGL
enum EditCmd { CMD_NONE = 0, CMD_ADD_CUBE, CMD_ADD_SPHERE, CMD_COLOR, CMD_COPY, CMD_DELETE, CMD_SAVE, CMD_REVERT, CMD_FOCUS, CMD_PLAYER };

struct Hold { float c[3] = {0, 0, 0}; int id = -1; bool held = false; };  // round hold-button (x, y, radius)

struct UI {
  void init();
  void frame(Settings& s, Scene& sc, int& sel, int w, int h, float fps, const StickView& st);
  static float fsFor(int w, int h, float scale = 1.f);   // text size in 8x12 cell units
  bool down(int id, float x, float y);   // true = the UI took this touch
  void move(int id, float x, float y);
  bool up(int id);
  void cancel();
  void notify(const char* msg, float secs = 1.6f) { toast = msg; toastTime = secs; }

  Settings def;
  std::string savePath;
  bool open = false;            // settings panel
  bool edit = false;            // editor mode
  int tool = 0;                 // 0 move, 1 scale
  int cmd = CMD_NONE;           // set when an editor button is tapped
  bool showExp = false, showProp = false, showColor = false;   // editor panels
  Hold hb[2];                   // JUMP, or UP / DOWN while editing
  CodeEditor ed;                // the script editor (full screen)
  float codeBtnR[4] = {0, 0, 0, 0}, uiBtnR[4] = {0, 0, 0, 0};
  float topInset = 0;           // pixels under the phone's status bar (set by main)
  void flush(int w, int h);
  void drawToast(int w, int h, float fps);

  unsigned prog = 0, vao = 0, vbo = 0, tex = 0;
  int uiId = -1;
  float px = 0, py = 0, qx = 0, qy = 0;
  bool pressed = false, held = false, dirty = false;
  int activeSlider = -1;
  // explorer list scrolling / tapping
  bool listPressing = false, listMoved = false;
  float listStartY = 0, scrollStart = 0, expScroll = 0;
  int listRow = -1, pickRow = -1;
  float btnR[4] = {0, 0, 0, 0}, editBtnR[4] = {0, 0, 0, 0}, panR[4] = {0, 0, 0, 0}, edR[4] = {0, 0, 0, 0};
  float lpR[4] = {0, 0, 0, 0}, rpR[4] = {0, 0, 0, 0};
  Settings* cur = nullptr;
  std::string toast;
  float toastTime = 0;
  std::vector<float> v;
};
