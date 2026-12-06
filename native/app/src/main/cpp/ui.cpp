#include "engine.h"
#include "font.h"
#include <GLES3/gl3.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

static const char* UI_VS = R"(#version 300 es
layout(location=0) in vec2 aP;
layout(location=1) in vec2 aUV;
layout(location=2) in vec4 aC;
uniform vec2 uScr;
out vec2 vUV;
out vec4 vC;
void main() {
  vec2 n = aP / uScr * 2.0 - 1.0;
  gl_Position = vec4(n.x, -n.y, 0.0, 1.0);
  vUV = aUV;
  vC = aC;
}
)";

static const char* UI_FS = R"(#version 300 es
precision mediump float;
in vec2 vUV;
in vec4 vC;
uniform sampler2D uTex;
out vec4 o;
void main() {
  float t = texture(uTex, vec2(max(vUV.x, 0.0), vUV.y)).r;
  vec2 p = vec2(vUV.x + 1.5, vUV.y - 0.5) * 2.0;
  float c = smoothstep(1.0, 0.92, length(p));
  float a = (vUV.x < -0.5) ? c : t;
  o = vec4(vC.rgb, vC.a * a);
}
)";

// ---- settings file ----
bool loadSettings(const std::string& path, Settings& s) {
  FILE* f = fopen(path.c_str(), "r");
  if (!f) return false;
  Settings t;
  int n = fscanf(f, "%d %f %f %f %f", &t.quality, &t.sunElev, &t.sunAz, &t.sunStr, &t.bright);
  fclose(f);
  if (n != 5 || t.quality < 0 || t.quality > 3) return false;
  s = t;
  return true;
}

void saveSettings(const std::string& path, const Settings& s) {
  FILE* f = fopen(path.c_str(), "w");
  if (!f) return;
  fprintf(f, "%d %.1f %.1f %.2f %.2f\n", s.quality, s.sunElev, s.sunAz, s.sunStr, s.bright);
  fclose(f);
}

// ---- drawing helpers (atlas = 96 cells of 8x12, last cell is solid) ----
static const float ATLAS_W = 768.f;

static void quad(std::vector<float>& v, float x, float y, float w, float h,
                 float u0, float v0, float u1, float v1, const float* c) {
  float p[6][4] = {{x, y, u0, v0}, {x + w, y, u1, v0}, {x, y + h, u0, v1},
                   {x + w, y, u1, v0}, {x + w, y + h, u1, v1}, {x, y + h, u0, v1}};
  for (auto& q : p) {
    for (int i = 0; i < 4; i++) v.push_back(q[i]);
    for (int i = 0; i < 4; i++) v.push_back(c[i]);
  }
}

static void rect(std::vector<float>& v, float x, float y, float w, float h, const float* c) {
  float u = (95 * 8 + 4) / ATLAS_W;
  quad(v, x, y, w, h, u, 0.5f, u, 0.5f, c);
}

// circle: u in [-2,-1] is a marker, the shader draws the round shape
static void circle(std::vector<float>& v, float cx, float cy, float r, const float* c) {
  quad(v, cx - r, cy - r, 2 * r, 2 * r, -2.f, 0.f, -1.f, 1.f, c);
}

static void text(std::vector<float>& v, float x, float y, const char* s, int fs, const float* c) {
  for (; *s; s++, x += 8 * fs) {
    int g = *s - 32;
    if (g < 0 || g > 94) g = 31;  // '?'
    if (g == 0) continue;         // space
    quad(v, x, y, 8.f * fs, 12.f * fs, (g * 8 + 0.02f) / ATLAS_W, 0, (g * 8 + 7.98f) / ATLAS_W, 1, c);
  }
}

void UI::init() {
  prog = linkProgram(UI_VS, UI_FS);
  const int GW = 8, GH = 12, N = 96, TW = GW * N;
  std::vector<unsigned char> pix(TW * GH, 0);
  for (int g = 0; g < 95; g++)
    for (int r = 0; r < GH; r++)
      for (int b = 0; b < GW; b++)
        if (FONT[g][r] & (0x80 >> b)) pix[r * TW + g * GW + b] = 255;
  for (int r = 0; r < GH; r++)
    for (int b = 0; b < GW; b++) pix[r * TW + 95 * GW + b] = 255;

  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glGenTextures(1, &tex);
  glBindTexture(GL_TEXTURE_2D, tex);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, TW, GH, 0, GL_RED, GL_UNSIGNED_BYTE, pix.data());
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

  glGenVertexArrays(1, &vao);
  glBindVertexArray(vao);
  glGenBuffers(1, &vbo);
  glBindBuffer(GL_ARRAY_BUFFER, vbo);
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 32, (void*)0);
  glEnableVertexAttribArray(1);
  glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 32, (void*)8);
  glEnableVertexAttribArray(2);
  glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, 32, (void*)16);
  glBindVertexArray(0);

  uiId = -1; pressed = held = dirty = false; activeSlider = -1;
  for (Hold& b : hb) { b.id = -1; b.held = false; }
}

int UI::fsFor(int w, int h) {
  return std::max(2, (int)(std::min(w, h) / 540.f * 1.5f + 0.5f));
}

bool UI::down(int id, float x, float y) {
  for (Hold& b : hb) {
    float dx = x - b.c[0], dy = y - b.c[1];
    if (b.c[2] > 0 && b.id < 0 && dx * dx + dy * dy <= b.c[2] * b.c[2]) {
      b.id = id; b.held = true;
      return true;
    }
  }
  auto in = [&](const float* r) { return x >= r[0] && x <= r[0] + r[2] && y >= r[1] && y <= r[1] + r[3]; };
  bool hit = in(btnR) || in(editBtnR) || (open && in(panR)) || (edit && in(edR));
  if (!hit || uiId >= 0) return false;
  uiId = id; px = qx = x; py = qy = y;
  pressed = true; held = true;
  return true;
}

void UI::move(int id, float x, float y) {
  if (id == uiId) { px = x; py = y; }
}

bool UI::up(int id) {
  for (Hold& b : hb)
    if (id == b.id) { b.id = -1; b.held = false; return true; }
  if (id != uiId) return false;
  uiId = -1; held = false; activeSlider = -1;
  if (dirty && cur) saveSettings(savePath, *cur);
  dirty = false;
  return true;
}

void UI::cancel() {
  for (Hold& b : hb) { b.id = -1; b.held = false; }
  up(uiId);
}

void UI::frame(Settings& s, int w, int h, float fps, const StickView& st) {
  cur = &s;
  bool press = pressed;
  pressed = false;
  v.clear();

  const int fs = fsFor(w, h);
  const float cw = 8.f * fs, ch = 12.f * fs, pad = 4.f * fs, gap = 3.f * fs;
  const float WHITE[4] = {1, 1, 1, 1}, DARK[4] = {0, 0, 0, 0.72f}, BTN[4] = {0.22f, 0.22f, 0.26f, 0.95f};
  const float ON[4] = {0.17f, 0.5f, 0.97f, 1}, TRACK[4] = {0.1f, 0.1f, 0.12f, 0.95f};
  auto hit = [&](float x, float y, float bw, float bh) {
    return qx >= x && qx <= x + bw && qy >= y && qy <= y + bh;
  };

  // on-screen joystick (appears where your left thumb lands)
  const float JR = 44.f * fs;
  float scx, scy, kx, ky;
  if (st.on) {
    scx = st.sx; scy = st.sy;
    float dx = st.x - st.sx, dy = st.y - st.sy, l = sqrtf(dx * dx + dy * dy);
    if (l > JR) { dx *= JR / l; dy *= JR / l; }
    kx = scx + dx; ky = scy + dy;
  } else {
    scx = std::max(JR * 1.6f, w * 0.14f); scy = h - JR * 1.8f;
    kx = scx; ky = scy;
  }
  const float HB[4] = {1, 1, 1, st.on ? 0.22f : 0.12f}, HK[4] = {1, 1, 1, st.on ? 0.55f : 0.3f};
  circle(v, scx, scy, JR, HB);
  circle(v, kx, ky, JR * 0.42f, HK);

  // hold buttons: JUMP while playing, UP / DOWN while editing
  if (!edit) {
    hb[0].c[0] = w - JR * 1.9f; hb[0].c[1] = h - JR * 1.9f; hb[0].c[2] = JR * 0.8f;
    hb[1].c[2] = 0;
  } else {
    hb[0].c[0] = w - JR * 1.9f; hb[0].c[1] = h - JR * 3.5f; hb[0].c[2] = JR * 0.7f;
    hb[1].c[0] = w - JR * 1.9f; hb[1].c[1] = h - JR * 1.7f; hb[1].c[2] = JR * 0.7f;
  }
  for (int i = 0; i < 2; i++) {
    if (hb[i].c[2] <= 0) continue;
    const float C[4] = {1, 1, 1, hb[i].held ? 0.5f : 0.25f};
    circle(v, hb[i].c[0], hb[i].c[1], hb[i].c[2], C);
    const char* lb = !edit ? "JUMP" : (i == 0 ? "UP" : "DOWN");
    text(v, hb[i].c[0] - strlen(lb) * cw / 2, hb[i].c[1] - ch / 2, lb, fs, WHITE);
  }

  // top buttons: SETTINGS and EDIT / PLAY
  float bx = pad, by = pad, bw = 8 * cw + 2 * pad, bh = ch + 2 * pad;
  btnR[0] = bx; btnR[1] = by; btnR[2] = bw; btnR[3] = bh;
  rect(v, bx, by, bw, bh, open ? ON : DARK);
  text(v, bx + pad, by + pad, "SETTINGS", fs, WHITE);
  if (press && hit(bx, by, bw, bh)) open = !open;

  float ex = bx + bw + gap, ew = 4 * cw + 2 * pad;
  editBtnR[0] = ex; editBtnR[1] = by; editBtnR[2] = ew; editBtnR[3] = bh;
  if (press && hit(ex, by, ew, bh)) edit = !edit;
  rect(v, ex, by, ew, bh, edit ? ON : DARK);
  text(v, ex + pad, by + pad, edit ? "PLAY" : "EDIT", fs, WHITE);

  float topEnd = by + bh;
  edR[0] = edR[1] = edR[2] = edR[3] = 0;
  if (edit) {
    char sb[48];
    if (selName.empty()) snprintf(sb, sizeof sb, "TAP A BLOCK");
    else snprintf(sb, sizeof sb, "SEL: %s", selName.c_str());
    float lw = strlen(sb) * cw + 2 * pad;
    rect(v, ex + ew + gap, by, lw, bh, DARK);
    text(v, ex + ew + gap + pad, by + pad, sb, fs, WHITE);

    // editor toolbar (wraps to a second row on narrow screens)
    struct Tb { const char* l; int c; };
    static const Tb TB[] = {{"MOVE", -1}, {"SCALE", -2}, {"+CUBE", CMD_ADD_CUBE}, {"+SPHERE", CMD_ADD_SPHERE},
                            {"COLOR", CMD_COLOR}, {"COPY", CMD_COPY}, {"DELETE", CMD_DELETE},
                            {"SAVE", CMD_SAVE}, {"REVERT", CMD_REVERT}};
    const float rowH = ch + pad, maxX = w - pad;
    float tx = pad, ty = by + bh + gap, x1 = tx, y1 = ty;
    for (const Tb& t : TB) {
      float bwid = (strlen(t.l) + 2) * cw;
      if (x1 + bwid > maxX) { x1 = tx; y1 += rowH + gap; }
      bool on = (t.c == -1 && tool == 0) || (t.c == -2 && tool == 1);
      rect(v, x1, y1, bwid, rowH, on ? ON : BTN);
      text(v, x1 + cw, y1 + (rowH - ch) / 2, t.l, fs, WHITE);
      if (press && hit(x1, y1, bwid, rowH)) {
        if (t.c == -1) tool = 0;
        else if (t.c == -2) tool = 1;
        else cmd = t.c;
      }
      x1 += bwid + gap;
    }
    edR[0] = tx; edR[1] = ty; edR[2] = w - 2 * pad; edR[3] = y1 + rowH - ty;
    topEnd = y1 + rowH;
  }

  // fps counter (top right)
  char fb[24];
  snprintf(fb, sizeof fb, "%d FPS", (int)(fps + 0.5f));
  float fw = strlen(fb) * cw + 2 * pad;
  rect(v, w - fw - pad, pad, fw, bh, DARK);
  text(v, w - fw, pad + pad, fb, fs, WHITE);

  if (open) {
    const float PW = 26 * cw, qH = ch + pad, trH = ch + pad;
    const float blk = ch + gap + trH + 2 * gap;
    const float PH = pad + ch + gap + qH + 2 * gap + 4 * blk + (ch + pad) + pad;
    const float x = pad, y = topEnd + gap;
    panR[0] = x; panR[1] = y; panR[2] = PW; panR[3] = PH;
    rect(v, x, y, PW, PH, DARK);

    const float x0 = x + pad, iw = PW - 2 * pad;
    float cy = y + pad;
    text(v, x0, cy, "GRAPHICS", fs, WHITE);
    cy += ch + gap;

    static const char* QN[4] = {"LOW", "MED", "HIGH", "ULTRA"};
    float qx0 = x0;
    for (int i = 0; i < 4; i++) {
      float qw = (strlen(QN[i]) + 2) * cw;
      rect(v, qx0, cy, qw, qH, s.quality == i ? ON : BTN);
      text(v, qx0 + cw, cy + (qH - ch) / 2, QN[i], fs, WHITE);
      if (press && hit(qx0, cy, qw, qH)) { s.quality = i; dirty = true; }
      qx0 += qw + gap;
    }
    cy += qH + 2 * gap;

    auto slider = [&](int id, const char* name, float& val, float lo, float hi, int dec) {
      char buf[48];
      if (dec == 0) snprintf(buf, sizeof buf, "%s %d", name, (int)(val + 0.5f));
      else snprintf(buf, sizeof buf, "%s %.1f", name, val);
      text(v, x0, cy, buf, fs, WHITE);
      cy += ch + gap;
      rect(v, x0, cy, iw, trH, TRACK);
      if (press && hit(x0, cy, iw, trH)) activeSlider = id;
      if (held && activeSlider == id) {
        float t = std::min(1.f, std::max(0.f, (px - x0) / iw));
        val = lo + t * (hi - lo);
        dirty = true;
      }
      float t = (val - lo) / (hi - lo);
      rect(v, x0, cy, iw * t, trH, ON);
      rect(v, x0 + iw * t - cw / 4, cy - fs, cw / 2, trH + 2 * fs, WHITE);
      cy += trH + 2 * gap;
    };
    slider(1, "SUN HEIGHT", s.sunElev, 2, 85, 0);
    slider(2, "SUN DIRECTION", s.sunAz, 0, 360, 0);
    slider(3, "SUN STRENGTH", s.sunStr, 0, 3, 1);
    slider(4, "BRIGHTNESS", s.bright, 0.5f, 2, 1);

    float rw = 7 * cw, rh = ch + pad;
    rect(v, x0, cy, rw, rh, BTN);
    text(v, x0 + cw, cy + (rh - ch) / 2, "RESET", fs, WHITE);
    if (press && hit(x0, cy, rw, rh)) { s = def; dirty = true; }
  }

  // short message (SAVED, ADDED ...)
  if (toastTime > 0) {
    toastTime -= 1.f / std::max(fps, 10.f);
    float tw = toast.size() * cw + 4 * pad;
    rect(v, (w - tw) / 2, h * 0.12f, tw, ch + 2 * pad, DARK);
    text(v, (w - tw) / 2 + 2 * pad, h * 0.12f + pad, toast.c_str(), fs, WHITE);
  }

  // draw
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glViewport(0, 0, w, h);
  glDisable(GL_DEPTH_TEST);
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glUseProgram(prog);
  glUniform2f(glGetUniformLocation(prog, "uScr"), (float)w, (float)h);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, tex);
  glUniform1i(glGetUniformLocation(prog, "uTex"), 0);
  glBindVertexArray(vao);
  glBindBuffer(GL_ARRAY_BUFFER, vbo);
  glBufferData(GL_ARRAY_BUFFER, v.size() * sizeof(float), v.data(), GL_STREAM_DRAW);
  glDrawArrays(GL_TRIANGLES, 0, (GLsizei)(v.size() / 8));
  glBindVertexArray(0);
  glDisable(GL_BLEND);
}
