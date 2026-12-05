#include "engine.h"
#include <android/asset_manager.h>
#include <cstdio>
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

static void parseColor(const string& s, float* c) {
  unsigned r, g, b;
  if (s.size() == 7 && s[0] == '#' && sscanf(s.c_str() + 1, "%2x%2x%2x", &r, &g, &b) == 3) {
    c[0] = r / 255.f; c[1] = g / 255.f; c[2] = b / 255.f;
    return;
  }
  for (const Named& n : NAMES)
    if (s == n.n) { c[0] = n.r; c[1] = n.g; c[2] = n.b; return; }
}

bool loadScene(AAssetManager* am, const char* file, Scene& sc) {
  AAsset* a = AAssetManager_open(am, file, AASSET_MODE_BUFFER);
  if (!a) return false;
  string txt((const char*)AAsset_getBuffer(a), AAsset_getLength(a));
  AAsset_close(a);

  sc.objs.clear();
  istringstream in(txt);
  string line;
  while (getline(in, line)) {
    istringstream ss(line);
    vector<string> p;
    string w;
    while (ss >> w) p.push_back(w);
    if (p.empty()) continue;

    Obj* o = nullptr;
    if (p.size() >= 2)
      for (Obj& x : sc.objs) if (x.name == p[1]) o = &x;

    if (p[0] == "make" && p.size() >= 3) {
      Obj n; n.name = p[1]; n.type = p[2];
      sc.objs.push_back(n);
    } else if (p[0] == "move" && p.size() >= 5 && o) {
      for (int i = 0; i < 3; i++) o->pos[i] += num(p[i + 2]);
    } else if (p[0] == "scale" && p.size() >= 5 && o) {
      for (int i = 0; i < 3; i++) o->scl[i] = num(p[i + 2]);
    } else if (p[0] == "color" && p.size() >= 3 && o) {
      parseColor(p[2], o->col);
    } else if (p[0] == "sun" && p.size() >= 3) {
      sc.sunElev = num(p[1]); sc.sunAz = num(p[2]);
    }
  }
  return true;
}
