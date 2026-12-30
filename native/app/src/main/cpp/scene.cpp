#include "engine.h"
#include <android/asset_manager.h>
#include <algorithm>
#include <cstdio>
#include <dirent.h>
#include <cstdlib>
#include <sstream>
using namespace std;

struct Named { const char* n; float r, g, b; };
static const Named NAMES[] = {
  {"red", .9f, .1f, .1f},   {"green", .1f, .7f, .2f},  {"blue", .1f, .2f, .9f},
  {"white", 1, 1, 1},       {"black", .05f, .05f, .05f}, {"gray", .5f, .5f, .5f},
  {"yellow", 1, .9f, .1f},  {"orange", 1, .5f, .1f},   {"purple", .6f, .2f, .8f},
  {"pink", 1, .5f, .7f},    {"brown", .45f, .28f, .15f}};

static float num(const string& s) { return strtof(s.c_str(), nullptr); }

void parseColor(const string& s, float* c) {
  unsigned r, g, b;
  if (s.size() == 7 && s[0] == '#' && sscanf(s.c_str() + 1, "%2x%2x%2x", &r, &g, &b) == 3) {
    c[0] = r / 255.f; c[1] = g / 255.f; c[2] = b / 255.f;
    return;
  }
  for (const Named& n : NAMES)
    if (s == n.n) { c[0] = n.r; c[1] = n.g; c[2] = n.b; return; }
}

static bool runScript(AAssetManager* am, const string& file, Scene& sc, int depth);

static string g_userDir;              // scripts you wrote in the in-app editor
static vector<string> g_zyoNames;     // .zyo files that game.txt loads, in order
static bool g_allowAssetScripts = true;

void setUserScriptDir(const string& dir) { g_userDir = dir; }
void setScriptFallbackAssets(bool allow) { g_allowAssetScripts = allow; }

static bool readUserFile(const string& name, string& out) {
  if (g_userDir.empty()) return false;
  FILE* f = fopen((g_userDir + "/" + name).c_str(), "rb");
  if (!f) return false;
  char buf[2048];
  size_t n;
  out.clear();
  while ((n = fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
  fclose(f);
  return true;
}

static bool readAsset(AAssetManager* am, const string& file, string& out) {
  AAsset* a = AAssetManager_open(am, file.c_str(), AASSET_MODE_BUFFER);
  if (!a) return false;
  out.assign((const char*)AAsset_getBuffer(a), AAsset_getLength(a));
  AAsset_close(a);
  return true;
}

// Runs script text line by line. "load other.txt" runs another script from assets.
static void runText(AAssetManager* am, const string& txt, Scene& sc, int depth) {
  istringstream in(txt);
  string line;
  while (getline(in, line)) {
    istringstream ss(line);
    vector<string> p;
    string w;
    while (ss >> w) p.push_back(w);
    if (p.empty() || p[0][0] == '#') continue;  // blank line or comment

    if (p[0] == "load" && p.size() >= 2) {
      if (p[1].size() > 4 && p[1].compare(p[1].size() - 4, 4, ".zyo") == 0) {   // a ZyoSlash+ script
        string t;
        g_zyoNames.push_back(p[1]);
        if (readUserFile(p[1], t) || readAsset(am, p[1], t)) zyoAdd(p[1], t);   // your edited copy wins
        else zyoFail(p[1], "file not found");
      } else {
        runScript(am, p[1], sc, depth + 1);
      }
    } else if (p[0] == "on" && p.size() >= 4) {
      Rule r;
      r.event = p[1]; r.target = p[2]; r.action = p[3];
      r.args.assign(p.begin() + 4, p.end());
      sc.rules.push_back(r);
    } else if (p[0] == "player" && p.size() >= 3) {
      PlayerCfg& pl = sc.player;
      if (p[1] == "color") parseColor(p[2], pl.col);
      else if (p[1] == "speed") pl.speed = num(p[2]);
      else if (p[1] == "jump") pl.jump = num(p[2]);
      else if (p[1] == "model") pl.model = p[2] == "block" ? 1 : (p[2] == "egg" ? 2 : 0);
      else if (p[1] == "spawn" && p.size() >= 5) for (int i = 0; i < 3; i++) pl.spawn[i] = num(p[i + 2]);
    } else if (p[0] == "camera" && p.size() >= 2) {
      if (p[1] == "first") sc.player.third = false;
      else if (p[1] == "third") {
        sc.player.third = true;
        if (p.size() >= 3) sc.player.camDist = num(p[2]);
      }
    } else if (p[0] == "sun" && p.size() >= 3) {
      sc.sunElev = num(p[1]); sc.sunAz = num(p[2]);
    } else if (p[0] == "ground" && p.size() >= 2) {
      sc.showGround = (p[1] != "off" && p[1] != "0");
    } else if (p[0] == "make" && p.size() >= 3) {
      Obj n; n.name = p[1]; n.type = p[2];
      sc.objs.push_back(n);
    } else if (p.size() >= 2) {
      Obj* o = nullptr;
      for (Obj& x : sc.objs) if (x.name == p[1]) o = &x;
      if (!o) continue;
      if (p[0] == "move" && p.size() >= 5) for (int i = 0; i < 3; i++) o->pos[i] += num(p[i + 2]);
      else if (p[0] == "scale" && p.size() >= 5) for (int i = 0; i < 3; i++) o->scl[i] = num(p[i + 2]);
      else if (p[0] == "rotate" && p.size() >= 3) o->rot = num(p[2]);
      else if (p[0] == "color" && p.size() >= 3) parseColor(p[2], o->col);
    }
  }
}

static bool runScript(AAssetManager* am, const string& file, Scene& sc, int depth) {
  if (depth > 4) return false;
  AAsset* a = AAssetManager_open(am, file.c_str(), AASSET_MODE_BUFFER);
  if (!a) return false;
  string txt((const char*)AAsset_getBuffer(a), AAsset_getLength(a));
  AAsset_close(a);
  runText(am, txt, sc, depth);
  return true;
}

bool loadScene(AAssetManager* am, const char* file, Scene& sc) {
  sc.objs.clear();
  sc.rules.clear();
  zyoClear();
  g_zyoNames.clear();
  sc.player = PlayerCfg();
  return runScript(am, file, sc, 0);
}

// level saved by the editor: replaces the blocks from game.txt
bool loadLevel(AAssetManager* am, const std::string& path, Scene& sc) {
  FILE* f = fopen(path.c_str(), "r");
  if (!f) return false;
  string txt;
  char buf[1024];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, f)) > 0) txt.append(buf, n);
  fclose(f);
  sc.objs.clear();
  if (txt.find("# minity v2") != string::npos) sc.rules.clear();  // new-style level carries its own scripts
  runText(am, txt, sc, 1);
  return true;
}

// Loads a self-contained experience scene without merging the built-in game.txt.
bool loadExperienceLevel(AAssetManager* am, const std::string& path, Scene& sc) {
  sc = Scene();
  zyoClear();
  g_zyoNames.clear();
  FILE* f = fopen(path.c_str(), "r");
  if (!f) return false;
  string txt;
  char buf[1024];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, f)) > 0) txt.append(buf, n);
  fclose(f);
  runText(am, txt, sc, 1);
  return true;
}

// (Re)load every ZyoSlash+ script: the ones game.txt loads (if allowed), then any in the active scripts dir
void reloadZyo(AAssetManager* am) {
  zyoClear();
  if (g_allowAssetScripts) {
    for (const string& n : g_zyoNames) {
      string t;
      if (readUserFile(n, t) || readAsset(am, n, t)) zyoAdd(n, t);
      else zyoFail(n, "file not found");
    }
  }
  if (g_userDir.empty()) return;
  DIR* d = opendir(g_userDir.c_str());
  if (!d) return;
  vector<string> extra;
  while (dirent* e = readdir(d)) {
    string nm = e->d_name;
    bool listed = g_allowAssetScripts &&
                  find(g_zyoNames.begin(), g_zyoNames.end(), nm) != g_zyoNames.end();
    if (nm.size() > 4 && nm.compare(nm.size() - 4, 4, ".zyo") == 0 && !listed)
      extra.push_back(nm);
  }
  closedir(d);
  sort(extra.begin(), extra.end());
  for (const string& nm : extra) {
    string t;
    if (readUserFile(nm, t)) zyoAdd(nm, t);
  }
}
