#include "engine.h"
#include "uidraw.h"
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
  int n = fscanf(f, "%d %f %f %f %f %d %f %d", &t.quality, &t.sunElev, &t.sunAz, &t.sunStr, &t.bright, &t.hideHud, &t.textScale, &t.hideStatus);
  fclose(f);
  if (n < 5 || t.quality < 0 || t.quality > 3) return false;
  if (t.textScale < 0.7f || t.textScale > 1.6f) t.textScale = 1.f;
  s = t;
  return true;
}

void saveSettings(const std::string& path, const Settings& s) {
  FILE* f = fopen(path.c_str(), "w");
  if (!f) return;
  fprintf(f, "%d %.1f %.1f %.2f %.2f %d %.2f %d\n", s.quality, s.sunElev, s.sunAz, s.sunStr, s.bright, s.hideHud, s.textScale, s.hideStatus);
  fclose(f);
}

// shared with the code editor
void uiRect(std::vector<float>& v, float x, float y, float w, float h, const float* c) { dRect(v, x, y, w, h, c); }
void uiText(std::vector<float>& v, float x, float y, const char* s, float fs, const float* c) { dText(v, x, y, s, fs, c); }

void UI::init() {
  prog = linkProgram(UI_VS, UI_FS);
  // smooth anti-aliased glyph atlas (see font.h)
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glGenTextures(1, &tex);
  glBindTexture(GL_TEXTURE_2D, tex);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, FONT_ATLAS_W, FONT_ATLAS_H, 0, GL_RED, GL_UNSIGNED_BYTE, FONT_ATLAS);
  glGenerateMipmap(GL_TEXTURE_2D);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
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
  listPressing = listMoved = false; pickRow = -1;
  dropOpen = false;
  for (Hold& b : hb) { b.id = -1; b.held = false; }
}

float UI::fsFor(int w, int h, float scale) {
  return std::max(2.f, std::min(w, h) / 540.f * 1.5f) * scale;
}

// ---------------------------------------------------------------- console
void UI::log(const std::string& msg, int kind) {
  if (msg.empty()) return;
  if (!logText.empty() && logText.back() == msg && logKind.back() == kind) { logCount.back()++; }
  else { logText.push_back(msg); logKind.push_back(kind); logCount.push_back(1); }
  if (logText.size() > 300) { logText.erase(logText.begin()); logKind.erase(logKind.begin()); logCount.erase(logCount.begin()); }
  logDirty = true;
}

void UI::notify(const char* msg, float secs, bool toLog) {
  toast = msg;
  toastTime = secs;
  if (toLog) log(msg, strncmp(msg, "ZYO", 3) == 0 ? 2 : 0);
}

// ---------------------------------------------------------------- touch
bool UI::down(int id, float x, float y) {
  if (start.open) { start.down(id, x, y); return true; }   // start screen takes every touch
  if (ed.open) { ed.down(id, x, y); return true; }   // the code editor takes every touch
  if (!exitPrompt) {
    for (Hold& b : hb) {
      float dx = x - b.c[0], dy = y - b.c[1];
      if (b.c[2] > 0 && b.id < 0 && dx * dx + dy * dy <= b.c[2] * b.c[2]) {
        b.id = id; b.held = true;
        return true;
      }
    }
  }
  bool hit = dropOpen || exitPrompt;        // open menu / modal takes the next tap
  for (size_t i = 0; i < hitR.size() && !hit; i++) if (hitR[i].has(x, y)) hit = true;
  if (!hit || uiId >= 0) return false;
  uiId = id; px = qx = x; py = qy = y; scrubX = x;
  pressed = true; held = true;
  return true;
}

void UI::move(int id, float x, float y) {
  if (start.open) { start.move(id, x, y); return; }
  if (ed.open) { ed.move(id, x, y); return; }
  if (id == uiId) { px = x; py = y; }
}

bool UI::up(int id) {
  if (start.open) { start.up(id); return true; }
  bool editorWasOpen = ed.open;
  ed.up(id);
  if (editorWasOpen) return true;
  for (Hold& b : hb)
    if (id == b.id) { b.id = -1; b.held = false; return true; }
  if (id != uiId) return false;
  uiId = -1; held = false; activeSlider = -1;
  if (listPressing) {                       // a tap (not a scroll) on a list picks that row
    if (!listMoved) { pickRow = listRow; pickWhich = listWhich; }
    listPressing = false;
  }
  if (dirty && cur) saveSettings(savePath, *cur);
  dirty = false;
  return true;
}

void UI::cancel() {
  start.scrollId = -1;
  ed.scrollId = -1; ed.heldId = -1;
  for (Hold& b : hb) { b.id = -1; b.held = false; }
  listMoved = true;
  up(uiId);
}

// ---------------------------------------------------------------- layout
// 1 row if the toolbar buttons fit side by side, else 2 rows
static int toolbarRows(float cw, float pad, float gap, float ch, float availW, bool edit) {
  float bs = ch + 2 * pad;
  float left = 2 * cw + 2 * pad;
  if (edit) left += 3 * gap + (4 * cw + 2 * pad) + (5 * cw + 2 * pad) + (5 * cw + 2 * pad);
  float right = (4 * cw + 2 * pad) + gap + (8 * cw + 2 * pad) + gap + (6 * cw + 2 * pad);
  float mid = 3 * bs + 2 * gap;
  return (left + mid + right + 6 * gap <= availW) ? 1 : 2;
}

void UI::layout(int w, int h, const Settings& s) {
  const float fs = fsFor(w, h, s.textScale);
  const float cw = 8 * fs, ch = 12 * fs, pad = 4 * fs, gap = 3 * fs, rr = ch + pad;
  const bool hide = s.hideHud != 0;

  safeR = {inset[0], inset[1], (float)w - inset[0] - inset[2], (float)h - inset[1] - inset[3]};
  sceneR = {0, 0, (float)w, (float)h};
  menuR = toolR = hierR = inspR = bottomR = sheetR = tabsR = statusR = sceneTabR = Rc();
  docks = sheet = false;

  toolRows = toolbarRows(cw, pad, gap, ch, safeR.w, edit);
  const float bs = ch + 2 * pad;
  const float tbH = toolRows * bs + (toolRows + 1) * gap;
  if (!edit) { tbBottom = safeR.y + tbH; return; }          // playing: the scene fills the screen
  if (hide) { tbBottom = safeR.y + bs + 2 * gap; return; }

  menuR = {safeR.x, safeR.y, safeR.w, rr};
  toolR = {safeR.x, menuR.y + menuR.h, safeR.w, tbH};
  tbBottom = toolR.y + toolR.h;
  const float sbH = ch + pad;
  statusR = {safeR.x, safeR.y + safeR.h - sbH, safeR.w, sbH};
  const float y0 = tbBottom, yEnd = statusR.y;

  const float HW = 22 * cw, IW = 28 * cw;
  if (safeR.w - HW - IW >= 0.36f * safeR.w) {               // wide screen: real docks like desktop Unity
    docks = true;
    if (showHier) hierR = {safeR.x, y0, HW, yEnd - y0};
    if (showInsp) inspR = {safeR.x + safeR.w - IW, y0, IW, yEnd - y0};
    const float cx0 = safeR.x + (showHier ? HW : 0), cx1 = safeR.x + safeR.w - (showInsp ? IW : 0);
    const float BH = std::max(5 * rr, 0.30f * (yEnd - y0));
    bottomR = {cx0, yEnd - BH, cx1 - cx0, BH};
    sceneTabR = {cx0, y0, cx1 - cx0, rr};
    sceneR = {cx0, y0 + rr, cx1 - cx0, (yEnd - BH) - (y0 + rr)};
  } else {                                                  // phone held upright: panels become tabs under the scene
    sheet = true;
    const float tabH = rr + pad;
    tabsR = {safeR.x, yEnd - tabH, safeR.w, tabH};
    const float sheetH = sheetTab >= 0 ? std::min(0.45f * (yEnd - y0), (yEnd - tabH) - (y0 + rr) - 4 * rr) : 0.f;
    sheetR = {safeR.x, tabsR.y - sheetH, safeR.w, sheetH};
    sceneTabR = {safeR.x, y0, safeR.w, rr};
    sceneR = {safeR.x, y0 + rr, safeR.w, sheetR.y - (y0 + rr)};
  }
}

// ---------------------------------------------------------------- frame
void UI::frame(Settings& s, Scene& sc, int& sel, int w, int h, float fps, const StickView& st) {
  cur = &s;
  bool press = pressed;
  pressed = false;
  v.clear();
  hitR.clear();

  if (start.open) {   // full-screen start screen
    for (int i = 0; i < 4; i++) start.inset[i] = inset[i];
    start.draw(v, w, h, fsFor(w, h, s.textScale), 1.f / std::max(fps, 10.f));
    drawToast(w, h, fps);
    flush(w, h);
    return;
  }

  if (ed.open) {   // full-screen script editor
    ed.topInset = inset[1];
    ed.draw(v, w, h, fsFor(w, h, s.textScale), 1.f / std::max(fps, 10.f));
    drawToast(w, h, fps);
    flush(w, h);
    return;
  }

  const float fs = fsFor(w, h, s.textScale), fb = fsFor(w, h);
  fc.fs = fs; fc.cw = 8 * fs; fc.ch = 12 * fs; fc.pad = 4 * fs; fc.gap = 3 * fs; fc.rr = fc.ch + fc.pad;
  fc.press = press; fc.w = w; fc.h = h;
  const float cw = fc.cw, ch = fc.ch, pad = fc.pad, gap = fc.gap;

  if (pickRow >= 0) { applyListPick(sc, sel); pickRow = -1; }
  if (sel >= (int)sc.objs.size()) sel = -1;
  layout(w, h, s);
  const bool hide = s.hideHud != 0;

  const bool modalPress = exitPrompt && press;
  if (exitPrompt) { press = fc.press = false; dropOpen = false; }

  // an open menu: a tap anywhere else closes it
  justClosed = -1;
  dropPress = dropOpen && press && dropR.has(qx, qy);
  if (dropOpen && press && !dropR.has(qx, qy)) { justClosed = dropWhich; dropOpen = false; }
  if (dropPress || (justClosed >= 0 && !menuR.has(qx, qy))) press = fc.press = false;

  if (docks || sheet) docksFrame(s, sc, sel, w, h);

  // ---- joystick + jump / up / down buttons over the scene ----
  {
    const float JR = 44.f * fb;
    const float sx0 = std::max(sceneR.x, inset[0]), sx1 = std::min(sceneR.x + sceneR.w, (float)w - inset[2]);
    const float sy1 = std::min(sceneR.y + sceneR.h, (float)h - inset[3]);
    float scx, scy, kx, ky;
    if (st.on) {
      scx = st.sx; scy = st.sy;
      float dx = st.x - st.sx, dy = st.y - st.sy, l = sqrtf(dx * dx + dy * dy);
      if (l > JR) { dx *= JR / l; dy *= JR / l; }
      kx = scx + dx; ky = scy + dy;
    } else {
      scx = sx0 + std::max(JR * 1.6f, (sx1 - sx0) * 0.14f); scy = sy1 - JR * 1.8f;
      kx = scx; ky = scy;
    }
    const float HB[4] = {1, 1, 1, st.on ? 0.22f : 0.12f}, HK[4] = {1, 1, 1, st.on ? 0.55f : 0.3f};
    dCircle(v, scx, scy, JR, HB);
    dCircle(v, kx, ky, JR * 0.42f, HK);

    if (!edit) {
      hb[0].c[0] = sx1 - JR * 1.9f; hb[0].c[1] = sy1 - JR * 1.9f; hb[0].c[2] = JR * 0.8f;
      hb[1].c[2] = 0;
    } else {
      float mid = (sx0 + sx1) / 2;
      hb[0].c[0] = mid - JR * 0.95f; hb[0].c[1] = sy1 - JR * 1.1f; hb[0].c[2] = JR * 0.7f;
      hb[1].c[0] = mid + JR * 0.95f; hb[1].c[1] = sy1 - JR * 1.1f; hb[1].c[2] = JR * 0.7f;
    }
    for (int i = 0; i < 2; i++) {
      if (hb[i].c[2] <= 0) continue;
      const float C[4] = {1, 1, 1, hb[i].held ? 0.5f : 0.25f};
      dCircle(v, hb[i].c[0], hb[i].c[1], hb[i].c[2], C);
      const char* lb = !edit ? "JUMP" : (i == 0 ? "UP" : "DOWN");
      dText(v, hb[i].c[0] - dTW(lb, fs) / 2, hb[i].c[1] - ch / 2, lb, fs, uc::white);
    }
  }

  if (docks || sheet) axisGizmo();

  if (edit && !hide) drawMenuBar(s, sc, sel);
  drawToolbar(s, sc, sel, fps);

  // ---- Project Settings (graphics, sun, text) ----
  if (open && !hide) {
    const float PW = std::min(26 * cw, (float)w - 2 * gap), qH = ch + pad, trH = ch + pad;
    const float blk = ch + gap + trH + 2 * gap;
    const float PH = pad + ch + gap + qH + 2 * gap + 5 * blk + 2 * (ch + pad + gap) + (ch + pad) + pad;
    const float x = safeR.x + gap, y = tbBottom + gap;
    Rc pr{x, y, PW, PH};
    addHit(pr);
    dRect(v, x, y, PW, PH, uc::panel);
    dOutline(v, x, y, PW, PH, 2, uc::line);

    const float x0 = x + pad, iw = PW - 2 * pad;
    float cy = y + pad;
    dText(v, x0, cy, "Project Settings - Graphics", fs, uc::text);
    cy += ch + gap;

    static const char* QN[4] = {"LOW", "MED", "HIGH", "ULTRA"};
    float qx0 = x0;
    for (int i = 0; i < 4; i++) {
      float qw = (strlen(QN[i]) + 2) * cw;
      if (button({qx0, cy, qw, qH}, QN[i], s.quality == i)) { s.quality = i; dirty = true; }
      qx0 += qw + gap;
    }
    cy += qH + 2 * gap;

    auto slider = [&](int id, const char* name, float& val, float lo, float hi, int dec) {
      char buf[48];
      if (dec == 0) snprintf(buf, sizeof buf, "%s %d", name, (int)(val + 0.5f));
      else snprintf(buf, sizeof buf, "%s %.1f", name, val);
      dText(v, x0, cy, buf, fs, uc::text);
      cy += ch + gap;
      Rc tr{x0, cy, iw, trH};
      addHit(tr);
      dRect(v, x0, cy, iw, trH, uc::field);
      if (press && hitq(tr)) activeSlider = id;
      if (held && activeSlider == id) {
        float t = std::min(1.f, std::max(0.f, (px - x0) / iw));
        val = lo + t * (hi - lo);
        dirty = true;
      }
      float t = (val - lo) / (hi - lo);
      dRect(v, x0, cy, iw * t, trH, uc::sel);
      dRect(v, x0 + iw * t - cw / 4, cy - fs, cw / 2, trH + 2 * fs, uc::white);
      cy += trH + 2 * gap;
    };
    slider(1, "SUN HEIGHT", s.sunElev, 2, 85, 0);
    slider(2, "SUN DIRECTION", s.sunAz, 0, 360, 0);
    slider(3, "SUN STRENGTH", s.sunStr, 0, 3, 1);
    slider(4, "BRIGHTNESS", s.bright, 0.5f, 2, 1);
    slider(5, "TEXT SIZE", s.textScale, 0.7f, 1.6f, 1);

    char sbt[32];
    snprintf(sbt, sizeof sbt, "STATUS BAR: %s", s.hideStatus ? "HIDDEN" : "SHOWN");
    float sw = (strlen(sbt) + 2) * cw, sh = ch + pad;
    if (button({x0, cy, sw, sh}, sbt, s.hideStatus != 0)) { s.hideStatus = s.hideStatus ? 0 : 1; dirty = true; }
    cy += sh + gap;

    char gdt[32];
    snprintf(gdt, sizeof gdt, "GROUND: %s", sc.showGround ? "ON" : "OFF");
    float gw = (strlen(gdt) + 2) * cw;
    if (button({x0, cy, gw, sh}, gdt, sc.showGround)) sc.showGround = !sc.showGround;
    cy += sh + gap;

    if (button({x0, cy, 7 * cw, ch + pad}, "RESET", false)) { s = def; dirty = true; }
  }

  dropdownFrame(s, sc, sel);
  if (exitPrompt) { fc.press = modalPress; exitPromptFrame(); }
  drawToast(w, h, fps);
  flush(w, h);
}

void UI::drawToast(int w, int h, float fps) {
  if (toastTime <= 0) return;
  const float fs = fsFor(w, h, cur ? cur->textScale : 1.f);
  const float cw = 8.f * fs, ch = 12.f * fs, pad = 4.f * fs, gap = 3.f * fs;
  const float DARK[4] = {0, 0, 0, 0.7f};
  toastTime -= 1.f / std::max(fps, 10.f);
  int maxc = std::max(12, (int)((w - 6 * pad) / cw));   // wrap long messages
  std::vector<std::string> lines;
  std::string curLine;
  for (char c : toast) {
    if (c == '\n') { lines.push_back(curLine); curLine.clear(); continue; }
    curLine += c;
    if ((int)curLine.size() >= maxc) {
      size_t sp = curLine.rfind(' ');
      if (sp != std::string::npos && sp > 0) { std::string rest = curLine.substr(sp + 1); curLine = curLine.substr(0, sp); lines.push_back(curLine); curLine = rest; }
      else { lines.push_back(curLine); curLine.clear(); }
    }
  }
  if (!curLine.empty() || lines.empty()) lines.push_back(curLine);
  if (lines.size() > 6) lines.resize(6);
  size_t widest = 0;
  for (const std::string& l : lines) widest = std::max(widest, l.size());
  float tw = widest * cw + 4 * pad, th = lines.size() * (ch + gap) - gap + 2 * pad;
  const float cx = sceneR.x + sceneR.w / 2;
  const float ty0 = std::max(tbBottom, (float)inset[1]) + gap * 2;
  dRect(v, cx - tw / 2, ty0, tw, th, DARK);
  for (size_t i = 0; i < lines.size(); i++)
    dText(v, cx - tw / 2 + 2 * pad, ty0 + pad + i * (ch + gap), lines[i].c_str(), fs, uc::white);
}

void UI::flush(int w, int h) {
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
