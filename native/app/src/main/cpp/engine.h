#pragma once
#include <string>
#include <vector>
#include <map>
#include <cstdint>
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
  bool showGround = true;            // "ground on" / "ground off"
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
bool loadExperienceLevel(AAssetManager* am, const std::string& path, Scene& out);
void setScriptFallbackAssets(bool allow);

// editor.cpp: picking, gizmo dragging math, saving
Ray makeRay(const Camera& c, int w, int h, float x, float y);
int pickObject(const Scene& sc, const Ray& r);
void gizmoSize(const Camera& c, const float center[3], float* len, float* thresh);
int pickAxis(const float center[3], float len, float thresh, const Ray& r);
float axisParam(const float center[3], int axis, const Ray& r, bool* ok);
bool saveLevel(const std::string& path, const Scene& sc);
std::string serializeLevel(const Scene& sc);
const float* paletteColor(int i);

// ui.cpp
bool loadSettings(const std::string& path, Settings& s);
void saveSettings(const std::string& path, const Settings& s);

// renderer.cpp
unsigned linkProgram(const char* vs, const char* fs);

struct Mesh { unsigned vao = 0, vbo = 0, ibo = 0; int count = 0; bool idx32 = false; };

// glb.cpp: glTF 2.0 binary loader (9 floats per vertex: pos xyz, normal xyz, color rgb; normalized to [-0.5, 0.5]^3)
struct MeshData {
  std::vector<float> verts;
  std::vector<uint32_t> idxs;
  float size[3] = {1, 1, 1};
};
bool loadGlb(const std::string& path, MeshData& out, std::string& err);
bool convertModelToGlb(const std::string& srcPath, const std::string& dstPath, std::string& err);

struct Renderer {
  bool init();
  // w, h = whole screen; vr = {x, y, width, height} of the Scene view inside it (pixels, top-left origin)
  void draw(const Scene& sc, const Camera& cam, int w, int h, const float* vr, const Settings& st,
            const PlayerPose& pose, const GizmoView& gz);
  void setModelsDir(const std::string& dir);
  void clearModels();
  const Mesh* modelMesh(const std::string& name);
  void ensureScene(int w, int h);
  void ensureShadow(int size);
  unsigned objProg = 0, skyProg = 0, depthProg = 0, presentProg = 0, gizmoProg = 0;
  Mesh cube, sphere, capsule;
  std::string modelsDir;
  std::map<std::string, Mesh> modelCache;
  std::map<std::string, bool> modelFailed;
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
  bool useAssets = true;    // false when editing inside an experience (scripts stay isolated)
  int kbReq = 0;            // 1 = show the phone keyboard, 2 = hide it (main.cpp does it)
  AAssetManager* am = nullptr;
  std::string dir;                       // folder for your scripts (inside the app's storage)
  std::string cfgPath;                   // optional global path for kb2.cfg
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

// ui.cpp + editorui.cpp: the touch UI, drawn with OpenGL. Play mode = joystick and buttons over the game.
// Edit mode = a Unity-style editor: menu bar, toolbar, Hierarchy, Scene, Inspector, Project / Console, status bar.
enum EditCmd { CMD_NONE = 0, CMD_ADD_CUBE, CMD_ADD_SPHERE, CMD_COLOR, CMD_COPY, CMD_DELETE, CMD_SAVE, CMD_REVERT, CMD_FOCUS, CMD_PLAYER, CMD_START_SCREEN, CMD_EXIT_SAVE, CMD_EXIT_DISCARD, CMD_IMPORT, CMD_SPAWN_MODEL };

struct Hold { float c[3] = {0, 0, 0}; int id = -1; bool held = false; };  // round hold-button (x, y, radius)

struct Rc {
  float x = 0, y = 0, w = 0, h = 0;
  bool has(float px, float py) const { return w > 0 && h > 0 && px >= x && px <= x + w && py >= y && py <= y + h; }
};

// projects.cpp: per-experience storage, legacy migration, and templates
struct ExpInfo {
  std::string id;        // folder name inside <internalDataPath>/experiences/
  std::string name;      // display name (stored in meta.txt)
  std::string templ;     // Empty / Baseplate / Obby / Imported
  long long updated = 0; // unix seconds for newest-first sorting
};

std::string expBaseDir(const std::string& rootDir);
std::string expDir(const std::string& rootDir, const std::string& id);
std::string expLevelPath(const std::string& rootDir, const std::string& id);
std::string expSettingsPath(const std::string& rootDir, const std::string& id);
std::string expScriptsDir(const std::string& rootDir, const std::string& id);
std::string expModelsDir(const std::string& rootDir, const std::string& id);
std::vector<std::string> listModels(const std::string& modelsDir);
bool importAssetFile(const std::string& srcPath, const std::string& dstDir, const std::string& displayName, std::string& outName);
void migrateLegacyProject(AAssetManager* am, const std::string& rootDir);
std::vector<ExpInfo> listExperiences(const std::string& rootDir);
bool createExperience(const std::string& rootDir, const std::string& name, int tmpl, std::string& outId, std::string& err);
bool renameExperience(const std::string& rootDir, const std::string& id, const std::string& newName, std::string& err);
bool deleteExperience(const std::string& rootDir, const std::string& id);
void touchExperience(const std::string& rootDir, const std::string& id);

// startscreen.cpp: Roblox Studio-style experience picker
enum { ST_NONE = 0, ST_OPEN };
enum { DLG_NONE = 0, DLG_NEW, DLG_RENAME, DLG_DELETE };

struct StartKey {
  float x = 0, y = 0, w = 0, h = 0;
  int action = 0, idx = -1;
  std::string label;
  float col[4] = {0.24f, 0.25f, 0.3f, 1};
  bool enabled = true;
};

struct StartScreen {
  bool open = true;
  int cmd = ST_NONE;
  std::string openId, rootDir, activeId;
  std::vector<ExpInfo> items;
  int dialog = DLG_NONE, dlgIdx = -1, tmpl = 1;  // 0 Empty, 1 Baseplate, 2 Obby
  std::string nameInput, status;
  bool statusErr = false;
  int kbReq = 0;               // 1 show phone keyboard, 2 hide phone keyboard
  float blink = 0, scrollY = 0;
  Rc listR;
  int scrollId = -1;
  float downY = 0, scrollStart = 0;
  bool moved = false;
  float inset[4] = {0, 0, 0, 0};  // left, top, right, bottom
  std::vector<StartKey> keys;

  void refresh();
  void openNew();
  void openRename(int idx);
  void openDelete(int idx);
  void closeDialog();
  void confirmDialog();
  void typedText(const std::string& s);
  void backspace();
  void back();
  void down(int id, float x, float y);
  void move(int id, float x, float y);
  void up(int id);
  void draw(std::vector<float>& v, int w, int h, float fs, float dt);
};

struct MenuItem { std::string label; int id = 0; bool checked = false, enabled = true; };

struct UI {
  void init();
  void layout(int w, int h, const Settings& s);   // where the Scene view and the panels go (call before drawing the scene)
  void frame(Settings& s, Scene& sc, int& sel, int w, int h, float fps, const StickView& st);
  static float fsFor(int w, int h, float scale = 1.f);   // text size in 8x12 cell units
  bool down(int id, float x, float y);   // true = the UI took this touch
  void move(int id, float x, float y);
  bool up(int id);
  void cancel();
  void notify(const char* msg, float secs = 1.6f, bool toLog = true);   // short message on screen (+ optional Console line)
  void log(const std::string& msg, int kind);        // 0 info, 1 warning, 2 error

  // ---- state the game loop reads / writes ----
  Settings def;
  std::string savePath;
  std::string expTitle;         // active experience display name for the menu bar
  std::string modelsDir;        // active experience models/ folder (.glb)
  std::string spawnModel;       // model filename requested by CMD_SPAWN_MODEL
  std::vector<std::string> modelNames;
  bool open = false;            // Project Settings panel
  bool exitPrompt = false;      // Save / Don't Save / Cancel modal for File > Start Screen
  bool edit = false;            // editor mode (false = playing)
  int tool = 0;                 // 0 move, 1 scale
  int cmd = CMD_NONE;           // set when an editor action needs the game loop
  bool paused = false;          // Pause button
  int stepReq = 0;              // Step button
  Hold hb[2];                   // JUMP, or UP / DOWN while editing
  CodeEditor ed;                // the script editor (full screen)
  StartScreen start;            // Roblox Studio-style start screen (full screen)
  float inset[4] = {0, 0, 0, 0};   // left, top, right, bottom: status bar / camera notch / nav bar (pixels)
  float camYaw = 0, camPitch = 0;  // for the little axis gizmo in the Scene view
  Rc sceneR;                    // where the 3D scene is drawn

  // ---- dock layout (computed by layout()) ----
  bool docks = false, sheet = false;
  bool showHier = true, showInsp = true;
  int bottomTab = 0;            // 0 Project, 1 Console   (landscape bottom dock)
  int sheetTab = -1;            // phone held upright: -1 none, 0 Hierarchy, 1 Inspector, 2 Project, 3 Console
  int toolRows = 1;
  float tbBottom = 0;           // y where the toolbar ends
  int justClosed = -1;          // which menu a tap just closed (so the same button does not reopen it)
  Rc safeR, menuR, toolR, hierR, inspR, bottomR, sheetR, tabsR, statusR, sceneTabR;
  bool foldT = true, foldR = true, foldS = true, foldP = true;   // Inspector foldouts

  // ---- menus ----
  bool dropOpen = false, dropPress = false;
  int dropWhich = -1;           // 0..4 = menu bar entry, 10 = Hierarchy "+"
  Rc dropR, dropAnchor;
  std::vector<MenuItem> dropItems;

  // ---- GL + touch state ----
  unsigned prog = 0, vao = 0, vbo = 0, tex = 0;
  int uiId = -1;
  float px = 0, py = 0, qx = 0, qy = 0, scrubX = 0;
  bool pressed = false, held = false, dirty = false;
  int activeSlider = -1;
  bool listPressing = false, listMoved = false;
  int listWhich = 0, listRow = -1, pickRow = -1, pickWhich = 0;
  float listStartY = 0, scrollStart = 0, scroll[4] = {0, 0, 0, 0};   // 1 Hierarchy, 2 Project, 3 Console
  int projTimer = 0;
  Settings* cur = nullptr;
  std::string toast;
  float toastTime = 0;
  std::vector<float> v;
  std::vector<Rc> hitR;         // everything that takes touches (rebuilt every frame)

  // ---- Console ----
  std::vector<std::string> logText;
  std::vector<int> logKind, logCount;
  bool logDirty = false;

  // ---- per-frame drawing context ----
  struct Fc { float fs = 3, cw = 24, ch = 36, pad = 12, gap = 9, rr = 48; bool press = false; int w = 0, h = 0; } fc;

  // editorui.cpp
  void drawToolbar(Settings& s, Scene& sc, int& sel, float fps);
  void drawMenuBar(Settings& s, Scene& sc, int& sel);
  void docksFrame(Settings& s, Scene& sc, int& sel, int w, int h);
  void hierarchyPanel(const Rc& r, Scene& sc, int& sel);
  void inspectorPanel(const Rc& r, Settings& s, Scene& sc, int sel);
  void consolePanel(const Rc& r);
  void projectPanel(const Rc& r);
  void bottomDock(const Rc& r);
  void sceneHeader(const Rc& r);
  void statusBar();
  void axisGizmo();
  void dropdownFrame(Settings& s, Scene& sc, int& sel);
  void exitPromptFrame();
  void openDrop(int which, const Rc& anchor, Settings& s, Scene& sc, int sel);
  void menuAction(int id, Settings& s, Scene& sc, int& sel);
  void applyListPick(Scene& sc, int& sel);
  void drawToast(int w, int h, float fps);
  void flush(int w, int h);
  // widgets
  void addHit(const Rc& r) { hitR.push_back(r); }
  bool hitq(const Rc& r) const { return r.has(qx, qy); }
  float tabHeader(const Rc& r, const char* title);
  bool button(const Rc& r, const char* label, bool active = false, const float* activeCol = nullptr, bool enabled = true);
  bool field(int id, const Rc& r, const char* axis, const float* axisCol, float& val, float step, float lo, float hi, int mode = 0, bool enabled = true);
  void listArea(int which, const Rc& r, float content);
  bool foldout(const Rc& r, const char* title, bool& openState);
};
