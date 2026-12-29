#pragma once
// Drawing helpers + the Unity-style dark colors, shared by ui.cpp and editorui.cpp.
#include <cmath>
#include <cstring>
#include <vector>

#ifndef FONT_CELL_W
#define FONT_CELL_W 24
#define FONT_CELL_H 36
#define FONT_COLS 48
#define FONT_ROWS 2
#define FONT_ATLAS_W 1152
#define FONT_ATLAS_H 72
#endif

// ---- Unity (dark skin) colors ----
namespace uc {
static const float bg[4]      = {0.157f, 0.157f, 0.157f, 1};   // #282828  behind panels
static const float panel[4]   = {0.220f, 0.220f, 0.220f, 1};   // #383838  panel body
static const float header[4]  = {0.176f, 0.176f, 0.176f, 1};   // tab strips, menu bar
static const float toolbar[4] = {0.204f, 0.204f, 0.204f, 1};   // toolbar
static const float field[4]   = {0.125f, 0.125f, 0.125f, 1};   // number / text boxes
static const float btn[4]     = {0.345f, 0.345f, 0.345f, 1};   // buttons
static const float alt[4]     = {0.243f, 0.243f, 0.243f, 1};   // every other list row
static const float sel[4]     = {0.173f, 0.365f, 0.529f, 1};   // #2C5D87  selected
static const float play[4]    = {0.235f, 0.471f, 0.745f, 1};   // play button when playing
static const float line[4]    = {0.098f, 0.098f, 0.098f, 1};   // dividers
static const float text[4]    = {0.824f, 0.824f, 0.824f, 1};
static const float dim[4]     = {0.545f, 0.545f, 0.545f, 1};
static const float white[4]   = {1, 1, 1, 1};
static const float axX[4]     = {0.89f, 0.33f, 0.29f, 1};
static const float axY[4]     = {0.55f, 0.82f, 0.28f, 1};
static const float axZ[4]     = {0.36f, 0.56f, 0.96f, 1};
static const float warn[4]    = {0.96f, 0.80f, 0.30f, 1};
static const float err[4]     = {0.96f, 0.42f, 0.42f, 1};
static const float shade[4]   = {0, 0, 0, 0.55f};             // translucent buttons over the game
}  // namespace uc

static inline void dVert(std::vector<float>& v, float x, float y, float u, float vv, const float* c) {
  v.push_back(x); v.push_back(y); v.push_back(u); v.push_back(vv);
  v.push_back(c[0]); v.push_back(c[1]); v.push_back(c[2]); v.push_back(c[3]);
}

static inline void dQuad(std::vector<float>& v, float x, float y, float w, float h,
                         float u0, float v0, float u1, float v1, const float* c) {
  dVert(v, x, y, u0, v0, c);         dVert(v, x + w, y, u1, v0, c);     dVert(v, x, y + h, u0, v1, c);
  dVert(v, x + w, y, u1, v0, c);     dVert(v, x + w, y + h, u1, v1, c); dVert(v, x, y + h, u0, v1, c);
}

static inline void dSolidUV(float& u, float& vv) {   // middle of the solid cell of the glyph atlas
  u = (47 * FONT_CELL_W + FONT_CELL_W / 2.f) / FONT_ATLAS_W;
  vv = (1 * FONT_CELL_H + FONT_CELL_H / 2.f) / FONT_ATLAS_H;
}

static inline void dRect(std::vector<float>& v, float x, float y, float w, float h, const float* c) {
  if (w <= 0 || h <= 0) return;
  float u, vv;
  dSolidUV(u, vv);
  dQuad(v, x, y, w, h, u, vv, u, vv, c);
}

static inline void dOutline(std::vector<float>& v, float x, float y, float w, float h, float t, const float* c) {
  dRect(v, x, y, w, t, c); dRect(v, x, y + h - t, w, t, c);
  dRect(v, x, y, t, h, c); dRect(v, x + w - t, y, t, h, c);
}

// circle: u in [-2,-1] is a marker, the shader draws the round shape
static inline void dCircle(std::vector<float>& v, float cx, float cy, float r, const float* c) {
  dQuad(v, cx - r, cy - r, 2 * r, 2 * r, -2.f, 0.f, -1.f, 1.f, c);
}

// triangle (drawn as a quad with a degenerate half, so every shape is 6 vertices)
static inline void dTri(std::vector<float>& v, float x1, float y1, float x2, float y2, float x3, float y3, const float* c) {
  float u, vv;
  dSolidUV(u, vv);
  dVert(v, x1, y1, u, vv, c); dVert(v, x2, y2, u, vv, c); dVert(v, x3, y3, u, vv, c);
  dVert(v, x3, y3, u, vv, c); dVert(v, x3, y3, u, vv, c); dVert(v, x3, y3, u, vv, c);
}

static inline void dLine(std::vector<float>& v, float x1, float y1, float x2, float y2, float th, const float* c) {
  float dx = x2 - x1, dy = y2 - y1, l = sqrtf(dx * dx + dy * dy);
  if (l < 0.01f) return;
  float nx = -dy / l * th / 2, ny = dx / l * th / 2;
  float u, vv;
  dSolidUV(u, vv);
  dVert(v, x1 + nx, y1 + ny, u, vv, c); dVert(v, x1 - nx, y1 - ny, u, vv, c); dVert(v, x2 + nx, y2 + ny, u, vv, c);
  dVert(v, x2 + nx, y2 + ny, u, vv, c); dVert(v, x1 - nx, y1 - ny, u, vv, c); dVert(v, x2 - nx, y2 - ny, u, vv, c);
}

static inline float dTW(const char* s, float fs) { return (float)strlen(s) * 8.f * fs; }

static inline void dText(std::vector<float>& v, float x, float y, const char* s, float fs, const float* c) {
  for (; *s; s++, x += 8 * fs) {
    int g = *s - 32;
    if (g < 0 || g > 94) g = 31;  // '?'
    if (g == 0) continue;         // space
    int col = g % FONT_COLS, row = g / FONT_COLS;
    dQuad(v, x, y, 8.f * fs, 12.f * fs, (col * FONT_CELL_W + 0.5f) / FONT_ATLAS_W, (row * FONT_CELL_H + 0.5f) / FONT_ATLAS_H,
          ((col + 1) * FONT_CELL_W - 0.5f) / FONT_ATLAS_W, ((row + 1) * FONT_CELL_H - 0.5f) / FONT_ATLAS_H, c);
  }
}

// text that stops at maxW pixels
static inline void dTextClip(std::vector<float>& v, float x, float y, const char* s, float fs, const float* c, float maxW) {
  int n = (int)(maxW / (8.f * fs));
  if (n <= 0) return;
  char buf[160];
  strncpy(buf, s, sizeof buf - 1);
  buf[sizeof buf - 1] = 0;
  if ((int)strlen(buf) > n) buf[n] = 0;
  dText(v, x, y, buf, fs, c);
}
