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

// ---- drawing helpers (atlas = 96 cells of 8x12, last cell is solid) ----
static const float AW = (float)FONT_ATLAS_W, AH = (float)FONT_ATLAS_H;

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
  float u = (47 * FONT_CELL_W + FONT_CELL_W / 2.f) / AW, vv = (1 * FONT_CELL_H + FONT_CELL_H / 2.f) / AH;   // middle of the solid cell
  quad(v, x, y, w, h, u, vv, u, vv, c);
}

// circle: u in [-2,-1] is a marker, the shader draws the round shape
static void circle(std::vector<float>& v, float cx, float cy, float r, const float* c) {
  quad(v, cx - r, cy - r, 2 * r, 2 * r, -2.f, 0.f, -1.f, 1.f, c);
}

static void text(std::vector<float>& v, float x, float y, const char* s, float fs, const float* c) {
  for (; *s; s++, x += 8 * fs) {
    int g = *s - 32;
    if (g < 0 || g > 94) g = 31;  // '?'
    if (g == 0) continue;         // space
    int col = g % FONT_COLS, row = g / FONT_COLS;
    quad(v, x, y, 8.f * fs, 12.f * fs, (col * FONT_CELL_W + 0.5f) / AW, (row * FONT_CELL_H + 0.5f) / AH,
         ((col + 1) * FONT_CELL_W - 0.5f) / AW, ((row + 1) * FONT_CELL_H - 0.5f) / AH, c);
  }
}

// shared with the code editor
void uiRect(std::vector<float>& v, float x, float y, float w, float h, const float* c) { rect(v, x, y, w, h, c); }
void uiText(std::vector<float>& v, float x, float y, const char* s, float fs, const float* c) { text(v, x, y, s, fs, c); }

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
  for (Hold& b : hb) { b.id = -1; b.held = false; }
}

float UI::fsFor(int w, int h, float scale) {
  return std::max(2.f, std::min(w, h) / 540.f * 1.5f) * scale;
}

bool UI::down(int id, float x, float y) {
  if (ed.open) { ed.down(id, x, y); return true; }   // the code editor takes every touch
  for (Hold& b : hb) {
    float dx = x - b.c[0], dy = y - b.c[1];
    if (b.c[2] > 0 && b.id < 0 && dx * dx + dy * dy <= b.c[2] * b.c[2]) {
      b.id = id; b.held = true;
      return true;
    }
  }
  auto in = [&](const float* r) { return r[2] > 0 && x >= r[0] && x <= r[0] + r[2] && y >= r[1] && y <= r[1] + r[3]; };
  bool hit = in(uiBtnR) || in(btnR) || in(editBtnR) || in(codeBtnR) || (open && in(panR)) || (edit && (in(edR) || in(lpR) || in(rpR)));
  if (!hit || uiId >= 0) return false;
  uiId = id; px = qx = x; py = qy = y;
  pressed = true; held = true;
  return true;
}

void UI::move(int id, float x, float y) {
  if (ed.open) { ed.move(id, x, y); return; }
  if (id == uiId) { px = x; py = y; }
}

bool UI::up(int id) {
  bool editorWasOpen = ed.open;
  ed.up(id);
  if (editorWasOpen) return true;
  for (Hold& b : hb)
    if (id == b.id) { b.id = -1; b.held = false; return true; }
  if (id != uiId) return false;
  uiId = -1; held = false; activeSlider = -1;
  if (listPressing) {                       // a tap (not a scroll) on the explorer picks that row
    if (!listMoved) pickRow = listRow;
    listPressing = false;
  }
  if (dirty && cur) saveSettings(savePath, *cur);
  dirty = false;
  return true;
}

void UI::cancel() {
  ed.scrollId = -1; ed.heldId = -1;
  for (Hold& b : hb) { b.id = -1; b.held = false; }
  listMoved = true;
  up(uiId);
}

static float clamp01(float t) { return std::min(1.f, std::max(0.f, t)); }

void UI::frame(Settings& s, Scene& sc, int& sel, int w, int h, float fps, const StickView& st) {
  cur = &s;
  bool press = pressed;
  pressed = false;
  v.clear();

  if (ed.open) {   // full-screen script editor
    ed.topInset = topInset;
    ed.draw(v, w, h, fsFor(w, h, s.textScale), 1.f / std::max(fps, 10.f));
    drawToast(w, h, fps);
    flush(w, h);
    return;
  }

  const int n = (int)sc.objs.size();
  if (pickRow >= 0) {                       // explorer row was tapped last frame
    sel = (pickRow == 0) ? -2 : (pickRow - 1 < n ? pickRow - 1 : -1);
    pickRow = -1;
  }
  if (sel >= n) sel = -1;
  Obj* o = (sel >= 0 && sel < n) ? &sc.objs[sel] : nullptr;
  const bool pl = (sel == -2);

  const float fb = fsFor(w, h);                    // size of the joystick and round buttons
  const float fs = fsFor(w, h, s.textScale);       // size of text and menus (TEXT SIZE in settings)
  const float cw = 8.f * fs, ch = 12.f * fs, pad = 4.f * fs, gap = 3.f * fs, rr = ch + pad;
  const float WHITE[4] = {1, 1, 1, 1}, DARK[4] = {0, 0, 0, 0.6f}, BTN[4] = {0.22f, 0.22f, 0.26f, 0.95f};
  const float ON[4] = {0.17f, 0.5f, 0.97f, 1}, TRACK[4] = {0.1f, 0.1f, 0.12f, 0.95f};
  auto hit = [&](float x, float y, float bw, float bh) {
    return qx >= x && qx <= x + bw && qy >= y && qy <= y + bh;
  };
  const float PWl = 22 * cw, PWr = 26 * cw;
  const bool narrow = w < PWl + PWr + 3 * pad;   // phone held upright: panels can't sit side by side

  // on-screen joystick (appears where your left thumb lands)
  const float JR = 44.f * fb;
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

  // hold buttons: JUMP while playing, UP / DOWN (bottom middle) while editing
  if (!edit) {
    hb[0].c[0] = w - JR * 1.9f; hb[0].c[1] = h - JR * 1.9f; hb[0].c[2] = JR * 0.8f;
    hb[1].c[2] = 0;
  } else {
    hb[0].c[0] = w / 2.f - JR * 0.95f; hb[0].c[1] = h - JR * 1.1f; hb[0].c[2] = JR * 0.7f;
    hb[1].c[0] = w / 2.f + JR * 0.95f; hb[1].c[1] = h - JR * 1.1f; hb[1].c[2] = JR * 0.7f;
  }
  for (int i = 0; i < 2; i++) {
    if (hb[i].c[2] <= 0) continue;
    const float C[4] = {1, 1, 1, hb[i].held ? 0.5f : 0.25f};
    circle(v, hb[i].c[0], hb[i].c[1], hb[i].c[2], C);
    const char* lb = !edit ? "JUMP" : (i == 0 ? "UP" : "DOWN");
    text(v, hb[i].c[0] - strlen(lb) * cw / 2, hb[i].c[1] - ch / 2, lb, fs, WHITE);
  }

  // top buttons: UI (hide / show every menu), SETTINGS, EDIT / PLAY, CODE.  They start below the status bar.
  float by = pad + topInset, bh = ch + 2 * pad, uw = 2 * cw + 2 * pad;
  uiBtnR[0] = pad; uiBtnR[1] = by; uiBtnR[2] = uw; uiBtnR[3] = bh;
  if (press && hit(pad, by, uw, bh)) { s.hideHud = s.hideHud ? 0 : 1; dirty = true; }
  const bool hideNow = s.hideHud != 0;
  {
    const float FAINT[4] = {0, 0, 0, 0.3f}, FT[4] = {1, 1, 1, 0.6f};
    rect(v, pad, by, uw, bh, hideNow ? FAINT : ON);
    text(v, pad + pad, by + pad, "UI", fs, hideNow ? FT : WHITE);
  }
  if (hideNow) {   // everything else is hidden: only the joystick, jump button and this small button stay
    for (float* r : {btnR, editBtnR, codeBtnR, panR, edR, lpR, rpR}) r[0] = r[1] = r[2] = r[3] = 0;
    drawToast(w, h, fps);
    flush(w, h);
    return;
  }
  float bx = pad + uw + gap, bw = 8 * cw + 2 * pad;
  btnR[0] = bx; btnR[1] = by; btnR[2] = bw; btnR[3] = bh;
  if (press && hit(bx, by, bw, bh)) {
    open = !open;
    if (open) { showExp = false; if (narrow) showProp = showColor = false; }
  }
  rect(v, bx, by, bw, bh, open ? ON : DARK);
  text(v, bx + pad, by + pad, "SETTINGS", fs, WHITE);

  float ex = bx + bw + gap, ew = 4 * cw + 2 * pad;
  editBtnR[0] = ex; editBtnR[1] = by; editBtnR[2] = ew; editBtnR[3] = bh;
  if (press && hit(ex, by, ew, bh)) edit = !edit;
  rect(v, ex, by, ew, bh, edit ? ON : DARK);
  text(v, ex + pad, by + pad, edit ? "PLAY" : "EDIT", fs, WHITE);

  float cx0 = ex + ew + gap, cwid = 4 * cw + 2 * pad;     // CODE = the script editor
  codeBtnR[0] = cx0; codeBtnR[1] = by; codeBtnR[2] = cwid; codeBtnR[3] = bh;
  if (press && hit(cx0, by, cwid, bh)) {
    ed.open = true;
    ed.loadConfig();
    ed.refreshList();
    ed.opened();            // brings up the phone keyboard if that is your setting
    if (ed.fileName.empty()) {
      std::string pick;
      for (const std::string& f : ed.fileNames) if (f == "Main.zyo") pick = f;
      if (pick.empty() && !ed.fileNames.empty()) pick = ed.fileNames[0];
      if (!pick.empty()) ed.openFile(pick); else ed.newScript();
    }
  }
  rect(v, cx0, by, cwid, bh, DARK);
  text(v, cx0 + pad, by + pad, "CODE", fs, WHITE);

  float topEnd = by + bh;
  edR[0] = edR[1] = edR[2] = edR[3] = 0;
  lpR[0] = lpR[1] = lpR[2] = lpR[3] = 0;
  rpR[0] = rpR[1] = rpR[2] = rpR[3] = 0;

  if (edit) {
    char sb[48];
    if (pl) snprintf(sb, sizeof sb, "SEL: TEST PLAYER");
    else if (o) snprintf(sb, sizeof sb, "SEL: %.12s", o->name.c_str());
    else snprintf(sb, sizeof sb, "TAP A BLOCK");
    float lw = strlen(sb) * cw + 2 * pad;
    rect(v, cx0 + cwid + gap, by, lw, bh, DARK);
    text(v, cx0 + cwid + gap + pad, by + pad, sb, fs, WHITE);

    // editor toolbar (wraps onto more rows on narrow screens)
    struct Tb { const char* l; int c; };
    static const Tb TB[] = {{"MOVE", -1}, {"SCALE", -2}, {"+CUBE", CMD_ADD_CUBE}, {"+SPHERE", CMD_ADD_SPHERE},
                            {"COPY", CMD_COPY}, {"DELETE", CMD_DELETE}, {"FOCUS", CMD_FOCUS}, {"PLAYER", CMD_PLAYER},
                            {"EXPLORER", -3}, {"PROPS", -4}, {"COLOR", -5}, {"SAVE", CMD_SAVE}, {"REVERT", CMD_REVERT}};
    float tx = pad, ty = by + bh + gap, x1 = tx, y1 = ty;
    for (const Tb& t : TB) {
      float bwid = (strlen(t.l) + 2) * cw;
      if (x1 + bwid > w - pad) { x1 = tx; y1 += rr + gap; }
      bool on = (t.c == -1 && tool == 0) || (t.c == -2 && tool == 1) ||
                (t.c == -3 && showExp) || (t.c == -4 && showProp) || (t.c == -5 && showColor);
      rect(v, x1, y1, bwid, rr, on ? ON : BTN);
      text(v, x1 + cw, y1 + (rr - ch) / 2, t.l, fs, WHITE);
      if (press && hit(x1, y1, bwid, rr)) {
        if (t.c == -1) tool = 0;
        else if (t.c == -2) tool = 1;
        else if (t.c == -3) { showExp = !showExp; if (showExp) { open = false; if (narrow) showProp = showColor = false; } }
        else if (t.c == -4) { showProp = !showProp; if (showProp) { showColor = false; if (narrow) { showExp = false; open = false; } } }
        else if (t.c == -5) { showColor = !showColor; if (showColor) { showProp = false; if (narrow) { showExp = false; open = false; } } }
        else {
          cmd = t.c;
          if (t.c == CMD_PLAYER) { showProp = true; showColor = false; if (narrow) { showExp = false; open = false; } }
        }
      }
      x1 += bwid + gap;
    }
    edR[0] = tx; edR[1] = ty; edR[2] = w - 2 * pad; edR[3] = y1 + rr - ty;
    topEnd = y1 + rr;
  }
  const float panY = topEnd + gap;

  // compact slider row: label on the left, value inside the track
  auto rowSlider = [&](float x0, float iw, float& cy, int id, const char* label, float& val,
                       float lo, float hi, int mode) {
    text(v, x0, cy + (rr - ch) / 2, label, fs, WHITE);
    float tx = x0 + 6 * cw, tw = iw - 6 * cw;
    rect(v, tx, cy, tw, rr, TRACK);
    if (press && hit(tx, cy, tw, rr)) activeSlider = id;
    if (held && activeSlider == id) {
      val = lo + clamp01((px - tx) / tw) * (hi - lo);
      if (mode == 0) val = roundf(val * 10.f) / 10.f;
    }
    float t = clamp01((val - lo) / (hi - lo));
    rect(v, tx, cy, tw * t, rr, ON);
    rect(v, tx + tw * t - cw / 6, cy - fs, cw / 3, rr + 2 * fs, WHITE);
    char b[16];
    if (mode == 1) snprintf(b, sizeof b, "%d", (int)(val * 255 + 0.5f));
    else snprintf(b, sizeof b, "%.1f", val);
    text(v, tx + (tw - strlen(b) * cw) / 2, cy + (rr - ch) / 2, b, fs, WHITE);
    cy += rr + gap;
  };

  // ---- EXPLORER (left): every block in the level, tap to select, drag to scroll ----
  if (edit && showExp) {
    const float x = pad, y = panY, x0 = x + pad, iw = PWl - 2 * pad;
    const int rows = n + 1;
    const float content = rows * rr;
    const float avail = std::max(3 * rr, std::min(h * 0.55f, h - y - 2 * pad));
    const float listH = std::min(content, avail);
    const float PH = pad + ch + gap + listH + pad;
    lpR[0] = x; lpR[1] = y; lpR[2] = PWl; lpR[3] = PH;
    rect(v, x, y, PWl, PH, DARK);
    char title[32];
    snprintf(title, sizeof title, "EXPLORER %d", n);
    text(v, x0, y + pad, title, fs, WHITE);

    const float listY = y + pad + ch + gap, maxScroll = std::max(0.f, content - listH);
    if (press && hit(x0, listY, iw, listH)) {
      listPressing = true; listMoved = false;
      listStartY = qy; scrollStart = expScroll;
      listRow = (int)floorf((qy - listY + expScroll) / rr);
    }
    if (held && listPressing) {
      if (fabsf(py - listStartY) > 12.f) listMoved = true;
      if (listMoved) expScroll = scrollStart + (listStartY - py);
    }
    expScroll = std::min(maxScroll, std::max(0.f, expScroll));

    int selRow = pl ? 0 : (o ? sel + 1 : -1);
    for (int i = 0; i < rows; i++) {
      float ry = listY + i * rr - expScroll;
      if (ry < listY - 0.5f || ry + rr > listY + listH + 0.5f) continue;   // only whole rows
      rect(v, x0, ry, iw, rr - 2, i == selRow ? ON : BTN);
      const float* c = (i == 0) ? sc.player.col : sc.objs[i - 1].col;
      const float sw[4] = {c[0], c[1], c[2], 1};
      rect(v, x0 + pad, ry + (rr - ch) / 2, ch, ch, sw);
      char nm[32];
      int maxc = (int)((iw - ch - 3 * pad) / cw);
      snprintf(nm, sizeof nm, "%.*s", std::min(maxc, 30), i == 0 ? "TEST PLAYER" : sc.objs[i - 1].name.c_str());
      text(v, x0 + pad + ch + pad, ry + (rr - ch) / 2, nm, fs, WHITE);
    }
  }

  // ---- PROPERTIES (right): type, position, size  /  player model, speed, jump ----
  if (edit && showProp) {
    const float x = w - PWr - pad, y = panY, x0 = x + pad, iw = PWr - 2 * pad;
    float PH;
    if (pl) PH = pad + 2 * (ch + gap) + (rr + gap) + 2 * (rr + gap) + (ch + gap) + pad;
    else if (o) PH = pad + (ch + gap) + 8 * (rr + gap) + pad;
    else PH = pad + ch + pad;
    rpR[0] = x; rpR[1] = y; rpR[2] = PWr; rpR[3] = PH;
    rect(v, x, y, PWr, PH, DARK);
    float cy = y + pad;
    if (pl) {
      text(v, x0, cy, "TEST PLAYER", fs, WHITE); cy += ch + gap;
      text(v, x0, cy, "MODEL", fs, WHITE); cy += ch + gap;
      static const char* MN[3] = {"CAPSULE", "BLOCK", "EGG"};
      float mx0 = x0;
      for (int i = 0; i < 3; i++) {
        float mw = (strlen(MN[i]) + 2) * cw;
        rect(v, mx0, cy, mw, rr, sc.player.model == i ? ON : BTN);
        text(v, mx0 + cw, cy + (rr - ch) / 2, MN[i], fs, WHITE);
        if (press && hit(mx0, cy, mw, rr)) sc.player.model = i;
        mx0 += mw + gap;
      }
      cy += rr + gap;
      rowSlider(x0, iw, cy, 16, "SPEED", sc.player.speed, 1, 12, 0);
      rowSlider(x0, iw, cy, 17, "JUMP", sc.player.jump, 3, 14, 0);
      text(v, x0, cy, "DRAG ARROWS: SPAWN", fs, WHITE);
    } else if (o) {
      char nm[32];
      snprintf(nm, sizeof nm, "%.24s", o->name.c_str());
      text(v, x0, cy, nm, fs, WHITE); cy += ch + gap;
      char tl[24];
      snprintf(tl, sizeof tl, "TYPE: %s", o->type == "sphere" ? "SPHERE" : "CUBE");
      float tw2 = (strlen(tl) + 2) * cw;
      rect(v, x0, cy, tw2, rr, BTN);
      text(v, x0 + cw, cy + (rr - ch) / 2, tl, fs, WHITE);
      if (press && hit(x0, cy, tw2, rr)) o->type = (o->type == "sphere") ? "cube" : "sphere";
      cy += rr + gap;
      int pre = presetOf(sc, o->name);   // one-tap behaviors: SPIN, BOB, SLIDE, JUMP PAD, KILL, COIN
      char sl[32];
      snprintf(sl, sizeof sl, "SCRIPT: %s", presetName(pre));
      float sw2 = (strlen(sl) + 2) * cw;
      rect(v, x0, cy, sw2, rr, pre ? ON : BTN);
      text(v, x0 + cw, cy + (rr - ch) / 2, sl, fs, WHITE);
      if (press && hit(x0, cy, sw2, rr)) setPreset(sc, o->name, pre >= 7 ? 0 : (pre + 1) % 7);
      cy += rr + gap;
      rowSlider(x0, iw, cy, 10, "POS X", o->pos[0], -30, 30, 0);
      rowSlider(x0, iw, cy, 11, "POS Y", o->pos[1], 0, 20, 0);
      rowSlider(x0, iw, cy, 12, "POS Z", o->pos[2], -30, 30, 0);
      rowSlider(x0, iw, cy, 13, "SCL X", o->scl[0], 0.1f, 12, 0);
      rowSlider(x0, iw, cy, 14, "SCL Y", o->scl[1], 0.1f, 12, 0);
      rowSlider(x0, iw, cy, 15, "SCL Z", o->scl[2], 0.1f, 12, 0);
    } else {
      text(v, x0, cy, "SELECT A BLOCK", fs, WHITE);
    }
  }

  // ---- COLOR (right): swatches + RGB for the selected block or the test player ----
  if (edit && showColor) {
    const float x = w - PWr - pad, y = panY, x0 = x + pad, iw = PWr - 2 * pad;
    float* col = pl ? sc.player.col : (o ? o->col : nullptr);
    const float sw = (iw - 5 * gap) / 6;
    const float PH = col ? pad + (ch + gap) + 2 * (sw + gap) + 3 * (rr + gap) + pad : pad + ch + pad;
    rpR[0] = x; rpR[1] = y; rpR[2] = PWr; rpR[3] = PH;
    rect(v, x, y, PWr, PH, DARK);
    float cy = y + pad;
    if (!col) {
      text(v, x0, cy, "SELECT A BLOCK", fs, WHITE);
    } else {
      text(v, x0, cy, pl ? "COLOR: TEST PLAYER" : "COLOR", fs, WHITE); cy += ch + gap;
      for (int i = 0; i < 12; i++) {
        float sx = x0 + (i % 6) * (sw + gap), sy = cy + (i / 6) * (sw + gap);
        const float* pc = paletteColor(i);
        const float C[4] = {pc[0], pc[1], pc[2], 1};
        rect(v, sx, sy, sw, sw, C);
        if (press && hit(sx, sy, sw, sw)) { col[0] = pc[0]; col[1] = pc[1]; col[2] = pc[2]; }
      }
      cy += 2 * (sw + gap);
      rowSlider(x0, iw, cy, 20, "RED", col[0], 0, 1, 1);
      rowSlider(x0, iw, cy, 21, "GREEN", col[1], 0, 1, 1);
      rowSlider(x0, iw, cy, 22, "BLUE", col[2], 0, 1, 1);
    }
  }

  // fps counter (top right)
  char fpsTxt[24];
  snprintf(fpsTxt, sizeof fpsTxt, "%d FPS", (int)(fps + 0.5f));
  float fw = strlen(fpsTxt) * cw + 2 * pad;
  rect(v, w - fw - pad, by, fw, bh, DARK);
  text(v, w - fw, by + pad, fpsTxt, fs, WHITE);

  // ---- SETTINGS (left) ----
  panR[0] = panR[1] = panR[2] = panR[3] = 0;
  if (open) {
    const float PW = 26 * cw, qH = ch + pad, trH = ch + pad;
    const float blk = ch + gap + trH + 2 * gap;
    const float PH = pad + ch + gap + qH + 2 * gap + 5 * blk + (ch + pad + gap) + (ch + pad) + pad;
    const float x = pad, y = panY;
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
        val = lo + clamp01((px - x0) / iw) * (hi - lo);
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
    slider(5, "TEXT SIZE", s.textScale, 0.7f, 1.6f, 1);

    {   // hide the phone's status bar while playing
      char sbt[32];
      snprintf(sbt, sizeof sbt, "STATUS BAR: %s", s.hideStatus ? "HIDDEN" : "SHOWN");
      float sw = (strlen(sbt) + 2) * cw, sh = ch + pad;
      rect(v, x0, cy, sw, sh, s.hideStatus ? ON : BTN);
      text(v, x0 + cw, cy + (sh - ch) / 2, sbt, fs, WHITE);
      if (press && hit(x0, cy, sw, sh)) { s.hideStatus = s.hideStatus ? 0 : 1; dirty = true; }
      cy += sh + gap;
    }

    float rw = 7 * cw, rh = ch + pad;
    rect(v, x0, cy, rw, rh, BTN);
    text(v, x0 + cw, cy + (rh - ch) / 2, "RESET", fs, WHITE);
    if (press && hit(x0, cy, rw, rh)) { s = def; dirty = true; }
  }

  drawToast(w, h, fps);
  flush(w, h);
}

void UI::drawToast(int w, int h, float fps) {
  const float fs = fsFor(w, h, cur ? cur->textScale : 1.f);
  const float cw = 8.f * fs, ch = 12.f * fs, pad = 4.f * fs, gap = 3.f * fs;
  const float WHITE[4] = {1, 1, 1, 1}, DARK[4] = {0, 0, 0, 0.6f};
  // short message (SAVED, ADDED ...)
  if (toastTime > 0) {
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
    const float ty0 = h * 0.12f + topInset;
    rect(v, (w - tw) / 2, ty0, tw, th, DARK);
    for (size_t i = 0; i < lines.size(); i++)
      text(v, (w - tw) / 2 + 2 * pad, ty0 + pad + i * (ch + gap), lines[i].c_str(), fs, WHITE);
  }

}

void UI::flush(int w, int h) {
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
