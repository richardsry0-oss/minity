#include "engine.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>

// ------------------------------------------------------------------
// Behaviors written in the Minity language:
//   on update <block> spin <deg/sec>
//   on update <block> bob <height> <speed>
//   on update <block> patrol <dx> <dy> <dz> <seconds>
//   on touch  <block> color <name|#hex>      hide      show
//   on touch  <block> bounce <power>         respawn
//   on touch  <block> teleport <x> <y> <z>   message <text...>
// ------------------------------------------------------------------

static Obj* findObj(Scene& sc, const std::string& n) {
  for (Obj& o : sc.objs) if (o.name == n) return &o;
  return nullptr;
}

static float arg(const std::vector<std::string>& a, size_t i, float d) {
  return i < a.size() ? strtof(a[i].c_str(), nullptr) : d;
}

// Is the player's body touching this block? (standing on top counts)
static bool overlaps(const Obj& o, const Camera& cam, bool* standing) {
  float feet = cam.y - 1.6f, head = feet + 1.8f, top = o.pos[1] + o.scl[1];
  bool xz = fabsf(cam.x - o.pos[0]) < o.scl[0] * 0.5f + 0.35f && fabsf(cam.z - o.pos[2]) < o.scl[2] * 0.5f + 0.35f;
  bool y = feet < top + 0.08f && head > o.pos[1] - 0.05f;
  if (standing) *standing = xz && fabsf(feet - top) < 0.15f;
  return xz && y;
}

void scriptStart(Scene& sc) {
  for (Obj& o : sc.objs) {
    for (int i = 0; i < 3; i++) o.base[i] = o.pos[i];
    o.touching = false;
  }
}

// things that move on their own; a platform carries the player standing on it
void scriptMove(Scene& sc, Camera& cam, float time, float dt) {
  for (const Rule& r : sc.rules) {
    if (r.event != "update") continue;
    Obj* o = findObj(sc, r.target);
    if (!o || !o->active()) continue;
    bool standing = false;
    overlaps(*o, cam, &standing);
    float ox = o->pos[0], oz = o->pos[2];
    if (r.action == "spin") {
      o->rot = fmodf(o->rot + arg(r.args, 0, 90) * dt, 360.f);
    } else if (r.action == "bob") {
      o->pos[1] = o->base[1] + arg(r.args, 0, 0.5f) * sinf(time * arg(r.args, 1, 2));
    } else if (r.action == "patrol") {
      float T = std::max(0.2f, arg(r.args, 3, 4));
      float ph = fmodf(time, 2 * T) / T;
      float t = ph <= 1 ? ph : 2 - ph;
      t = t * t * (3 - 2 * t);  // ease in and out
      for (int i = 0; i < 3; i++) o->pos[i] = o->base[i] + arg(r.args, i, 0) * t;
    }
    if (standing) { cam.x += o->pos[0] - ox; cam.z += o->pos[2] - oz; }
  }
}

static void runAction(Scene& sc, Obj& o, const Rule& r, Camera& cam, Player& pl, std::string* msg) {
  if (r.action == "color" && !r.args.empty()) parseColor(r.args[0], o.col);
  else if (r.action == "hide") o.visible = false;
  else if (r.action == "show") o.visible = true;
  else if (r.action == "bounce") { pl.vy = arg(r.args, 0, 12); pl.ground = false; }
  else if (r.action == "teleport") {
    cam.x = arg(r.args, 0, 0); cam.y = arg(r.args, 1, 0) + 1.6f; cam.z = arg(r.args, 2, 0);
    pl.vy = 0;
  } else if (r.action == "respawn") {
    cam.x = sc.player.spawn[0]; cam.y = sc.player.spawn[1] + 1.6f; cam.z = sc.player.spawn[2];
    pl.vy = 0;
  } else if (r.action == "message") {
    std::string t;
    for (size_t i = 0; i < r.args.size(); i++) t += (i ? " " : "") + r.args[i];
    *msg = t;
  }
}

// "on touch" rules fire once, the moment the player touches a block
void scriptTouch(Scene& sc, Camera& cam, Player& pl, std::string* msg) {
  for (size_t i = 0; i < sc.objs.size(); i++) {   // by index: ZyoSlash+ can add blocks while we loop
    Obj& o = sc.objs[i];
    bool now = o.active() && overlaps(o, cam, nullptr);
    bool enter = now && !o.touching;
    o.touching = now;
    if (!enter) continue;
    for (const Rule& r : sc.rules)
      if (r.event == "touch" && r.target == o.name) runAction(sc, o, r, cam, pl, msg);
    zyoTouched(sc, cam, pl, (int)i, msg);   // ZyoSlash+ GameGetFunction:Touched
  }
}

// ------------- one-tap behaviors for the editor's SCRIPT button -------------
const char* presetName(int i) {
  static const char* N[8] = {"NONE", "SPIN", "BOB", "SLIDE", "JUMP PAD", "KILL", "COIN", "CUSTOM"};
  return N[i < 0 || i > 7 ? 7 : i];
}

int presetOf(const Scene& sc, const std::string& name) {
  int found = 0;
  for (const Rule& r : sc.rules) {
    if (r.target != name) continue;
    int p = r.action == "spin" ? 1 : r.action == "bob" ? 2 : r.action == "patrol" ? 3 :
            r.action == "bounce" ? 4 : r.action == "respawn" ? 5 : r.action == "hide" ? 6 : 7;
    if (found == 0 || p != 7) found = p;
  }
  return found;
}

void removeRules(Scene& sc, const std::string& name) {
  std::vector<Rule> keep;
  for (const Rule& r : sc.rules) if (r.target != name) keep.push_back(r);
  sc.rules = keep;
}

void copyRules(Scene& sc, const std::string& from, const std::string& to) {
  std::vector<Rule> add;
  for (const Rule& r : sc.rules) if (r.target == from) { Rule c = r; c.target = to; add.push_back(c); }
  for (const Rule& r : add) sc.rules.push_back(r);
}

void setPreset(Scene& sc, const std::string& name, int p) {
  removeRules(sc, name);
  auto add = [&](const char* ev, const char* act, std::vector<std::string> a) {
    Rule r; r.event = ev; r.target = name; r.action = act; r.args = a;
    sc.rules.push_back(r);
  };
  Obj* o = findObj(sc, name);
  auto tint = [&](float r, float g, float b) { if (o) { o->col[0] = r; o->col[1] = g; o->col[2] = b; } };
  if (p == 1) add("update", "spin", {"90"});
  else if (p == 2) add("update", "bob", {"0.5", "2"});
  else if (p == 3) add("update", "patrol", {"4", "0", "0", "4"});
  else if (p == 4) { add("touch", "bounce", {"14"}); tint(.1f, .8f, .3f); }
  else if (p == 5) { add("touch", "respawn", {}); add("touch", "message", {"OUCH!"}); tint(.9f, .1f, .1f); }
  else if (p == 6) { add("touch", "message", {"COIN!"}); add("touch", "hide", {}); tint(1.f, .85f, .1f); }
}
