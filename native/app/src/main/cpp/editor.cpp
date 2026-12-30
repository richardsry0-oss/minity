#include "engine.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

static const float PAL[12][3] = {
  {.9f, .1f, .1f}, {1, .5f, .1f}, {1, .9f, .1f}, {.1f, .7f, .2f}, {.1f, .7f, .7f}, {.1f, .2f, .9f},
  {.6f, .2f, .8f}, {1, .5f, .7f}, {1, 1, 1}, {.5f, .5f, .5f}, {.15f, .15f, .17f}, {.45f, .28f, .15f}};

const float* paletteColor(int i) { return PAL[((i % 12) + 12) % 12]; }

static float dot3(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// ray from the camera through a screen point
Ray makeRay(const Camera& c, int w, int h, float x, float y) {
  const float PI = 3.14159265f;
  float cy = cosf(c.yaw), sy = sinf(c.yaw), cp = cosf(c.pitch), sp = sinf(c.pitch);
  float f[3] = {-sy * cp, sp, -cy * cp};
  float r[3] = {cy, 0, -sy};
  float u[3] = {r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0]};
  float tanH = tanf(30 * PI / 180), asp = (float)w / (float)h;
  float nx = x / w * 2 - 1, ny = 1 - y / h * 2;
  Ray R;
  R.o[0] = c.x; R.o[1] = c.y; R.o[2] = c.z;
  float l = 0;
  for (int i = 0; i < 3; i++) {
    R.d[i] = f[i] + r[i] * nx * tanH * asp + u[i] * ny * tanH;
    l += R.d[i] * R.d[i];
  }
  l = sqrtf(l);
  for (int i = 0; i < 3; i++) R.d[i] /= l;
  return R;
}

// nearest block under the ray (-1 = none). Blocks are boxes: base at pos.y, centered in x and z.
int pickObject(const Scene& sc, const Ray& r) {
  int best = -1;
  float bestT = 1e9f;
  for (size_t i = 0; i < sc.objs.size(); i++) {
    const Obj& o = sc.objs[i];
    if (!o.active()) continue;
    float mn[3] = {o.pos[0] - o.scl[0] / 2, o.pos[1], o.pos[2] - o.scl[2] / 2};
    float mx[3] = {o.pos[0] + o.scl[0] / 2, o.pos[1] + o.scl[1], o.pos[2] + o.scl[2] / 2};
    float t0 = 0, t1 = 1e9f;
    bool hit = true;
    for (int k = 0; k < 3 && hit; k++) {
      if (fabsf(r.d[k]) < 1e-8f) {
        if (r.o[k] < mn[k] || r.o[k] > mx[k]) hit = false;
      } else {
        float a = (mn[k] - r.o[k]) / r.d[k], b = (mx[k] - r.o[k]) / r.d[k];
        if (a > b) std::swap(a, b);
        t0 = std::max(t0, a);
        t1 = std::min(t1, b);
        if (t0 > t1) hit = false;
      }
    }
    if (hit && t0 < bestT) { bestT = t0; best = (int)i; }
  }
  return best;
}

// gizmo stays the same size on screen: scale with distance
void gizmoSize(const Camera& c, const float center[3], float* len, float* thresh) {
  float dx = center[0] - c.x, dy = center[1] - c.y, dz = center[2] - c.z;
  float dist = sqrtf(dx * dx + dy * dy + dz * dz);
  *len = std::max(0.8f, 0.18f * dist);
  *thresh = std::max(0.15f, 0.06f * dist);
}

// which gizmo arrow (0 x, 1 y, 2 z) is the finger on? -1 = none
int pickAxis(const float center[3], float len, float thresh, const Ray& r) {
  int best = -1;
  float bestD = 1e9f;
  for (int a = 0; a < 3; a++) {
    float A[3] = {0, 0, 0};
    A[a] = 1;
    float w0[3] = {center[0] - r.o[0], center[1] - r.o[1], center[2] - r.o[2]};
    float b = dot3(A, r.d), d = dot3(A, w0), e = dot3(r.d, w0);
    float den = 1 - b * b;
    float t = den > 1e-5f ? (b * e - d) / den : 0;
    t = std::min(len * 1.15f, std::max(0.f, t));
    float P[3] = {center[0] + A[0] * t, center[1] + A[1] * t, center[2] + A[2] * t};
    float PE[3] = {P[0] - r.o[0], P[1] - r.o[1], P[2] - r.o[2]};
    float s = dot3(PE, r.d);
    if (s < 0) continue;
    float Q[3] = {r.o[0] + r.d[0] * s, r.o[1] + r.d[1] * s, r.o[2] + r.d[2] * s};
    float dd = sqrtf((P[0] - Q[0]) * (P[0] - Q[0]) + (P[1] - Q[1]) * (P[1] - Q[1]) + (P[2] - Q[2]) * (P[2] - Q[2]));
    if (dd < thresh && dd < bestD) { bestD = dd; best = a; }
  }
  return best;
}

// where along the axis line is the finger pointing? (used to drag)
float axisParam(const float center[3], int axis, const Ray& r, bool* ok) {
  float A[3] = {0, 0, 0};
  A[axis] = 1;
  float w0[3] = {center[0] - r.o[0], center[1] - r.o[1], center[2] - r.o[2]};
  float b = dot3(A, r.d), d = dot3(A, w0), e = dot3(r.d, w0);
  float den = 1 - b * b;
  if (den < 1e-4f) { *ok = false; return 0; }
  *ok = true;
  return (b * e - d) / den;
}

// serializes the level in the same little language as game.txt
std::string serializeLevel(const Scene& sc) {
  std::string out;
  char buf[256];
  auto appendf = [&](const char* fmt, auto... args) {
    int n = snprintf(buf, sizeof buf, fmt, args...);
    if (n > 0) out.append(buf, std::min((size_t)n, sizeof buf - 1));
  };
  static const char* MODELS[3] = {"capsule", "block", "egg"};
  const PlayerCfg& p = sc.player;
  out += "# minity v2 - saved from the editor\n";
  appendf("sun %.1f %.1f\n", sc.sunElev, sc.sunAz);
  appendf("ground %s\n", sc.showGround ? "on" : "off");
  appendf("camera %s %.2f\n", p.third ? "third" : "first", p.camDist);
  appendf("player model %s\n", MODELS[p.model < 0 || p.model > 2 ? 0 : p.model]);
  appendf("player color #%02x%02x%02x\n", (int)(p.col[0] * 255 + 0.5f), (int)(p.col[1] * 255 + 0.5f),
          (int)(p.col[2] * 255 + 0.5f));
  appendf("player speed %.1f\nplayer jump %.1f\n", p.speed, p.jump);
  appendf("player spawn %.2f %.2f %.2f\n", p.spawn[0], p.spawn[1], p.spawn[2]);
  for (const Obj& o : sc.objs) {
    appendf("make %s %s\n", o.name.c_str(), o.type.c_str());
    appendf("move %s %.2f %.2f %.2f\n", o.name.c_str(), o.pos[0], o.pos[1], o.pos[2]);
    appendf("scale %s %.2f %.2f %.2f\n", o.name.c_str(), o.scl[0], o.scl[1], o.scl[2]);
    if (o.rot != 0) appendf("rotate %s %.1f\n", o.name.c_str(), o.rot);
    appendf("color %s #%02x%02x%02x\n", o.name.c_str(), (int)(o.col[0] * 255 + 0.5f),
            (int)(o.col[1] * 255 + 0.5f), (int)(o.col[2] * 255 + 0.5f));
  }
  for (const Rule& r : sc.rules) {
    appendf("on %s %s %s", r.event.c_str(), r.target.c_str(), r.action.c_str());
    for (const std::string& a : r.args) { out += ' '; out += a; }
    out += '\n';
  }
  return out;
}

bool saveLevel(const std::string& path, const Scene& sc) {
  std::string data = serializeLevel(sc);
  FILE* f = fopen(path.c_str(), "wb");
  if (!f) return false;
  bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
  if (fclose(f) != 0) ok = false;
  return ok;
}
