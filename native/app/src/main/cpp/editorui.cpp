// The Unity-style editor: menu bar, toolbar, Hierarchy, Scene view, Inspector, Project / Console, status bar.
#include "engine.h"
#include "uidraw.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

enum {
  M_SAVE = 100, M_REVERT, M_SETTINGS, M_CODE, M_HOME, M_DUP, M_DEL, M_FRAME, M_PLAYER, M_NEWSERVER, M_NEWCLIENT, M_NEWTABLE, M_IMPORT,
  M_PROJECT, M_CUBE, M_SPHERE, M_HIER, M_INSP, M_CONSOLE, M_STATUS, M_HIDE
};

static void fmtNum(char* b, size_t n, float v) {
  snprintf(b, n, "%.2f", v);
  if (strchr(b, '.')) {
    char* e = b + strlen(b) - 1;
    while (*e == '0') *e-- = 0;
    if (*e == '.') *e = 0;
  }
  if (!strcmp(b, "-0")) strcpy(b, "0");
}

// open the full-screen script editor (on a given file, or the last one / Main.zyo)
static void openCode(UI& u, const std::string& file) {
  u.ed.open = true;
  u.ed.loadConfig();
  u.ed.refreshList();
  u.ed.opened();
  if (!file.empty()) { u.ed.openFile(file); return; }
  if (u.ed.fileName.empty()) {
    std::string pick;
    for (const std::string& f : u.ed.fileNames) if (f == "Main.zyo") pick = f;
    if (pick.empty() && !u.ed.fileNames.empty()) pick = u.ed.fileNames[0];
    if (!pick.empty()) u.ed.openFile(pick); else u.ed.newScript(0);
  }
}

// ---------------------------------------------------------------- widgets
float UI::tabHeader(const Rc& r, const char* title) {
  dRect(v, r.x, r.y, r.w, fc.rr, uc::header);
  const float tw = dTW(title, fc.fs) + 2 * fc.cw;
  dRect(v, r.x, r.y, tw, fc.rr, uc::panel);
  dRect(v, r.x, r.y, tw, 3, uc::sel);
  dText(v, r.x + fc.cw, r.y + (fc.rr - fc.ch) / 2, title, fc.fs, uc::text);
  return tw;
}

bool UI::button(const Rc& r, const char* label, bool active, const float* activeCol, bool enabled) {
  addHit(r);
  const float* col = active ? (activeCol ? activeCol : uc::sel) : (edit ? uc::btn : uc::shade);
  if (!enabled) col = uc::header;
  dRect(v, r.x, r.y, r.w, r.h, col);
  if (edit) dRect(v, r.x, r.y + r.h - 2, r.w, 2, uc::line);
  if (label && *label)
    dText(v, r.x + (r.w - dTW(label, fc.fs)) / 2, r.y + (r.h - fc.ch) / 2, label, fc.fs, enabled ? uc::white : uc::dim);
  return enabled && fc.press && hitq(r);
}

// a number box: drag it sideways to change the value, like dragging a label in Unity
bool UI::field(int id, const Rc& r, const char* axis, const float* axisCol, float& val, float step, float lo, float hi, int mode, bool enabled) {
  addHit(r);
  float lw = 0;
  if (axis && *axis) {
    dText(v, r.x, r.y + (r.h - fc.ch) / 2, axis, fc.fs, enabled ? axisCol : uc::dim);
    lw = dTW(axis, fc.fs) + fc.gap;
  }
  const float bx = r.x + lw, bw = r.w - lw;
  dRect(v, bx, r.y, bw, r.h, uc::field);
  if (enabled && fc.press && hitq(r)) { activeSlider = id; scrubX = val; }
  bool changed = false;
  if (enabled && held && activeSlider == id) {
    float nv = scrubX + (px - qx) * step * 3.f / fc.fs;
    if (mode == 0) nv = roundf(nv * 10.f) / 10.f;
    nv = std::min(hi, std::max(lo, nv));
    changed = nv != val;
    val = nv;
    dOutline(v, bx, r.y, bw, r.h, 3, uc::sel);
  }
  char b[16];
  if (mode == 1) snprintf(b, sizeof b, "%d", (int)(val * 255 + 0.5f));
  else fmtNum(b, sizeof b, val);
  dTextClip(v, bx + fc.gap / 2, r.y + (r.h - fc.ch) / 2, b, fc.fs, enabled ? uc::text : uc::dim, bw - fc.gap / 2);
  return changed;
}

// a scrolling list: drag to scroll, tap to pick a row (the pick arrives on the next frame)
void UI::listArea(int which, const Rc& r, float content) {
  addHit(r);
  if (fc.press && hitq(r)) {
    listPressing = true; listMoved = false; listWhich = which;
    listStartY = qy; scrollStart = scroll[which];
    listRow = (int)floorf((qy - r.y + scroll[which]) / fc.rr);
  }
  if (held && listPressing && listWhich == which) {
    if (fabsf(py - listStartY) > 12.f) listMoved = true;
    if (listMoved) scroll[which] = scrollStart + (listStartY - py);
  }
  scroll[which] = std::min(std::max(0.f, content - r.h), std::max(0.f, scroll[which]));
}

bool UI::foldout(const Rc& r, const char* title, bool& openState) {
  addHit(r);
  dRect(v, r.x, r.y, r.w, r.h, uc::header);
  dRect(v, r.x, r.y, r.w, 2, uc::line);
  const float cx = r.x + fc.cw, cy = r.y + r.h / 2, k = fc.fs * 3;
  if (openState) dTri(v, cx - k, cy - k / 2, cx + k, cy - k / 2, cx, cy + k, uc::text);
  else dTri(v, cx - k / 2, cy - k, cx + k, cy, cx - k / 2, cy + k, uc::text);
  dText(v, r.x + 2 * fc.cw, r.y + (r.h - fc.ch) / 2, title, fc.fs, uc::white);
  if (fc.press && hitq(r)) openState = !openState;
  return openState;
}

// ---------------------------------------------------------------- toolbar (both modes)
void UI::drawToolbar(Settings& s, Scene& sc, int& sel, float fps) {
  const float cw = fc.cw, pad = fc.pad, gap = fc.gap, bs = fc.ch + 2 * pad;
  const bool hide = s.hideHud != 0;
  const float top = (edit && !hide) ? toolR.y : safeR.y;
  if (edit && !hide) {
    dRect(v, toolR.x, toolR.y, toolR.w, toolR.h, uc::toolbar);
    dRect(v, toolR.x, toolR.y + toolR.h - 2, toolR.w, 2, uc::line);
    addHit(toolR);
  }
  const float y1 = top + gap;
  Rc ui{safeR.x + gap, y1, 2 * cw + 2 * pad, bs};
  if (hide) {   // only a faint button to bring everything back
    addHit(ui);
    const float FAINT[4] = {0, 0, 0, 0.3f}, FT[4] = {1, 1, 1, 0.6f};
    dRect(v, ui.x, ui.y, ui.w, ui.h, FAINT);
    dText(v, ui.x + pad, ui.y + pad, "UI", fc.fs, FT);
    if (fc.press && hitq(ui)) { s.hideHud = 0; dirty = true; }
    return;
  }
  if (button(ui, "UI")) { s.hideHud = 1; dirty = true; }

  // Play | Pause | Step, in the middle
  const float mid = 3 * bs + 2 * gap;
  float mx = std::max(safeR.x + (safeR.w - mid) / 2, ui.x + ui.w + gap);
  const bool playing = !edit;
  Rc rp{mx, y1, bs, bs}, ra{mx + bs + gap, y1, bs, bs}, rs{mx + 2 * (bs + gap), y1, bs, bs};
  const bool pressPlay = button(rp, "", playing, uc::play);
  const bool pressPause = button(ra, "", playing && paused, uc::play, playing);
  const bool pressStep = button(rs, "", false, nullptr, playing && paused);
  const float k = bs * 0.22f, pcx = rp.x + bs / 2, pcy = rp.y + bs / 2;
  dTri(v, pcx - k * 0.8f, pcy - k, pcx - k * 0.8f, pcy + k, pcx + k, pcy, playing ? uc::white : uc::text);
  const float* c2 = playing ? uc::white : uc::dim;
  dRect(v, ra.x + bs / 2 - k * 0.8f, ra.y + bs / 2 - k, k * 0.55f, 2 * k, c2);
  dRect(v, ra.x + bs / 2 + k * 0.25f, ra.y + bs / 2 - k, k * 0.55f, 2 * k, c2);
  const float* c3 = (playing && paused) ? uc::white : uc::dim;
  dTri(v, rs.x + bs / 2 - k, rs.y + bs / 2 - k, rs.x + bs / 2 - k, rs.y + bs / 2 + k, rs.x + bs / 2 + k * 0.5f, rs.y + bs / 2, c3);
  dRect(v, rs.x + bs / 2 + k * 0.55f, rs.y + bs / 2 - k, k * 0.4f, 2 * k, c3);
  if (pressPlay) { edit = !edit; paused = false; stepReq = 0; open = false; dropOpen = false; }
  if (pressPause) paused = !paused;
  if (pressStep) stepReq = 1;

  // frame rate (right end of the first row)
  char fpsTxt[24];
  snprintf(fpsTxt, sizeof fpsTxt, "%d FPS", (int)(fps + 0.5f));
  const float fw = dTW(fpsTxt, fc.fs) + 2 * pad;
  const float fx = safeR.x + safeR.w - gap - fw;
  dRect(v, fx, y1, fw, bs, edit ? uc::field : uc::shade);
  dText(v, fx + pad, y1 + pad, fpsTxt, fc.fs, uc::text);

  // second group: tools on the left, Settings / Code on the right
  const float ty = toolRows == 1 ? y1 : y1 + bs + gap;
  float x = toolRows == 1 ? ui.x + ui.w + gap : safeR.x + gap;
  if (edit) {
    Rc rm{x, ty, 4 * cw + 2 * pad, bs};
    if (button(rm, "Move", tool == 0)) tool = 0;
    x += rm.w + gap;
    Rc rsc{x, ty, 5 * cw + 2 * pad, bs};
    if (button(rsc, "Scale", tool == 1)) tool = 1;
    x += rsc.w + gap;
    if (button({x, ty, 5 * cw + 2 * pad, bs}, "Focus")) cmd = CMD_FOCUS;
  }
  const float right = toolRows == 1 ? fx - gap : safeR.x + safeR.w - gap;
  Rc rset{right - (8 * cw + 2 * pad), ty, 8 * cw + 2 * pad, bs};
  Rc rcode{rset.x - gap - (4 * cw + 2 * pad), ty, 4 * cw + 2 * pad, bs};
  if (button(rcode, "Code")) openCode(*this, "");
  if (button(rset, "Settings", open)) open = !open;
  (void)sc; (void)sel;
}

// ---------------------------------------------------------------- menu bar + dropdown menus
void UI::drawMenuBar(Settings& s, Scene& sc, int& sel) {
  dRect(v, menuR.x, menuR.y, menuR.w, menuR.h, uc::header);
  dRect(v, menuR.x, menuR.y + menuR.h - 2, menuR.w, 2, uc::line);
  addHit(menuR);
  static const char* M[5] = {"File", "Edit", "Assets", "GameObject", "Window"};
  float x = menuR.x + fc.gap;
  for (int i = 0; i < 5; i++) {
    Rc r{x, menuR.y, dTW(M[i], fc.fs) + 2 * fc.cw, menuR.h};
    if (dropOpen && dropWhich == i) dRect(v, r.x, r.y, r.w, r.h - 2, uc::sel);
    dText(v, r.x + fc.cw, r.y + (r.h - fc.ch) / 2, M[i], fc.fs, uc::text);
    if (fc.press && hitq(r) && justClosed != i) openDrop(i, r, s, sc, sel);
    x += r.w;
  }
  std::string title = expTitle.empty() ? "Minity - SampleScene" : ("Minity - " + expTitle);
  if (x + dTW(title.c_str(), fc.fs) + 4 * fc.cw < menuR.x + menuR.w)
    dText(v, menuR.x + menuR.w - dTW(title.c_str(), fc.fs) - fc.cw, menuR.y + (menuR.h - fc.ch) / 2, title.c_str(), fc.fs, uc::dim);
}

void UI::openDrop(int which, const Rc& anchor, Settings& s, Scene& sc, int sel) {
  const bool has = sel >= 0 && sel < (int)sc.objs.size(), any = has || sel == -2;
  dropItems.clear();
  auto add = [&](const char* label, int id, bool enabled = true, bool checked = false) {
    MenuItem m; m.label = label; m.id = id; m.enabled = enabled; m.checked = checked;
    dropItems.push_back(m);
  };
  switch (which) {
    case 0: add("Save Scene", M_SAVE); add("Revert Scene", M_REVERT); add("Project Settings", M_SETTINGS); add("Script Editor", M_CODE); add("Start Screen", M_HOME); break;
    case 1: add("Duplicate", M_DUP, has); add("Delete", M_DEL, has); add("Frame Selected", M_FRAME, any); add("Select Test Player", M_PLAYER); break;
    case 2: add("Import (.glb / .obj / .fbx / .zip)", M_IMPORT); add("Create ServerScript", M_NEWSERVER); add("Create ClientScript", M_NEWCLIENT);
            add("Create ControlTablescript", M_NEWTABLE); add("Show Project", M_PROJECT); break;
    case 3: add("3D Object > Cube", M_CUBE); add("3D Object > Sphere", M_SPHERE); add("Frame Selected", M_FRAME, any); break;
    case 4: add("Hierarchy", M_HIER, true, sheet ? sheetTab == 0 : showHier); add("Inspector", M_INSP, true, sheet ? sheetTab == 1 : showInsp);
            add("Project", M_PROJECT); add("Console", M_CONSOLE); add("Phone Status Bar", M_STATUS, true, s.hideStatus == 0);
            add("Hide All UI", M_HIDE); break;
    default: add("Cube", M_CUBE); add("Sphere", M_SPHERE); add("Duplicate", M_DUP, has); add("Delete", M_DEL, has); break;
  }
  size_t longest = 0;
  for (const MenuItem& m : dropItems) longest = std::max(longest, m.label.size());
  const float wdt = (longest + 4) * fc.cw, hgt = dropItems.size() * fc.rr + 2 * fc.gap;
  dropR = {std::min(anchor.x, fc.w - inset[2] - wdt), std::min(anchor.y + anchor.h, fc.h - inset[3] - hgt), wdt, hgt};
  dropR.x = std::max(dropR.x, inset[0]);
  dropWhich = which; dropAnchor = anchor; dropOpen = true;
}

void UI::dropdownFrame(Settings& s, Scene& sc, int& sel) {
  if (!dropOpen) return;
  if (dropPress) {
    int row = (int)floorf((qy - dropR.y - fc.gap) / fc.rr);
    if (row >= 0 && row < (int)dropItems.size() && dropItems[row].enabled) {
      int id = dropItems[row].id;
      dropOpen = false;
      menuAction(id, s, sc, sel);
      return;
    }
  }
  const float SH[4] = {0, 0, 0, 0.35f};
  dRect(v, dropR.x + 8, dropR.y + 8, dropR.w, dropR.h, SH);   // drop shadow
  dRect(v, dropR.x, dropR.y, dropR.w, dropR.h, uc::panel);
  dOutline(v, dropR.x, dropR.y, dropR.w, dropR.h, 2, uc::line);
  for (size_t i = 0; i < dropItems.size(); i++) {
    const MenuItem& m = dropItems[i];
    const float y = dropR.y + fc.gap + i * fc.rr;
    if (held && px >= dropR.x && px <= dropR.x + dropR.w && py >= y && py < y + fc.rr && m.enabled)
      dRect(v, dropR.x + 2, y, dropR.w - 4, fc.rr, uc::sel);
    if (m.checked) {   // tick mark
      const float tx = dropR.x + fc.cw, ty = y + fc.rr / 2, k = fc.fs * 2.5f;
      dLine(v, tx - k, ty, tx - k / 4, ty + k, fc.fs, uc::white);
      dLine(v, tx - k / 4, ty + k, tx + k * 1.3f, ty - k, fc.fs, uc::white);
    }
    dText(v, dropR.x + 3 * fc.cw, y + (fc.rr - fc.ch) / 2, m.label.c_str(), fc.fs, m.enabled ? uc::text : uc::dim);
  }
}

void UI::exitPromptFrame() {
  const float cw = fc.cw, ch = fc.ch, pad = fc.pad, gap = fc.gap;
  const float bh = ch + 2 * pad;
  const float DIMBG[4] = {0, 0, 0, 0.62f};
  const float GREEN[4] = {0.15f, 0.60f, 0.30f, 1};
  const float RED[4] = {0.62f, 0.18f, 0.18f, 1};
  dRect(v, 0, 0, (float)fc.w, (float)fc.h, DIMBG);

  const float mw = std::min(safeR.w - 2 * pad, std::max(28 * cw, 0.62f * safeR.w));
  const float iw = mw - 2 * pad;
  const std::string nm = expTitle.empty() ? "this experience" : expTitle;
  const std::string body = "Save changes to \"" + nm + "\" before returning to the Start Screen?";
  const int maxc = std::max(14, (int)(iw / cw));
  std::vector<std::string> lines;
  std::string curLine;
  for (char c : body) {
    curLine += c;
    if ((int)curLine.size() >= maxc) {
      size_t sp = curLine.rfind(' ');
      if (sp != std::string::npos && sp > 0) {
        lines.push_back(curLine.substr(0, sp));
        curLine = curLine.substr(sp + 1);
      } else {
        lines.push_back(curLine);
        curLine.clear();
      }
    }
  }
  if (!curLine.empty() || lines.empty()) lines.push_back(curLine);

  const float minRowW = (dTW("Don't Save", fc.fs) + 2 * pad) * 3 + 2 * gap;
  const bool rowBtns = iw >= minRowW;
  const float btnsH = rowBtns ? bh : (3 * bh + 2 * gap);
  const float mh = pad + ch + gap + lines.size() * (ch + gap) + pad + btnsH + pad;
  const float mx = safeR.x + (safeR.w - mw) / 2;
  const float my = safeR.y + (safeR.h - mh) / 2;
  dRect(v, mx, my, mw, mh, uc::panel);
  dOutline(v, mx, my, mw, mh, 2, uc::line);

  float cy = my + pad;
  dText(v, mx + pad, cy, "Unsaved Changes", fc.fs, uc::white);
  cy += ch + gap;
  for (const std::string& l : lines) {
    dText(v, mx + pad, cy, l.c_str(), fc.fs, uc::text);
    cy += ch + gap;
  }
  cy += pad;

  if (rowBtns) {
    const float bw = (iw - 2 * gap) / 3.f;
    if (button({mx + pad, cy, bw, bh}, "Save", true, GREEN)) { exitPrompt = false; cmd = CMD_EXIT_SAVE; }
    if (button({mx + pad + bw + gap, cy, bw, bh}, "Don't Save", true, RED)) { exitPrompt = false; cmd = CMD_EXIT_DISCARD; }
    if (button({mx + pad + 2 * (bw + gap), cy, bw, bh}, "Cancel")) { exitPrompt = false; }
  } else {
    if (button({mx + pad, cy, iw, bh}, "Save", true, GREEN)) { exitPrompt = false; cmd = CMD_EXIT_SAVE; }
    cy += bh + gap;
    if (button({mx + pad, cy, iw, bh}, "Don't Save", true, RED)) { exitPrompt = false; cmd = CMD_EXIT_DISCARD; }
    cy += bh + gap;
    if (button({mx + pad, cy, iw, bh}, "Cancel")) { exitPrompt = false; }
  }
}

void UI::menuAction(int id, Settings& s, Scene& sc, int& sel) {
  switch (id) {
    case M_SAVE: cmd = CMD_SAVE; break;
    case M_REVERT: cmd = CMD_REVERT; break;
    case M_SETTINGS: open = true; break;
    case M_CODE: openCode(*this, ""); break;
    case M_HOME: cmd = CMD_START_SCREEN; break;
    case M_DUP: cmd = CMD_COPY; break;
    case M_DEL: cmd = CMD_DELETE; break;
    case M_FRAME: cmd = CMD_FOCUS; break;
    case M_PLAYER: cmd = CMD_PLAYER; break;
    case M_NEWSERVER: case M_NEWCLIENT: case M_NEWTABLE:
      ed.open = true; ed.loadConfig(); ed.refreshList(); ed.opened();
      ed.newScript(id - M_NEWSERVER);
      break;
    case M_CUBE: cmd = CMD_ADD_CUBE; break;
    case M_SPHERE: cmd = CMD_ADD_SPHERE; break;
    case M_HIER: if (sheet) sheetTab = sheetTab == 0 ? -1 : 0; else showHier = !showHier; break;
    case M_INSP: if (sheet) sheetTab = sheetTab == 1 ? -1 : 1; else showInsp = !showInsp; break;
    case M_IMPORT: cmd = CMD_IMPORT; break;
    case M_PROJECT: bottomTab = 0; if (sheet) sheetTab = 2; ed.refreshList(); modelNames = listModels(modelsDir); break;
    case M_CONSOLE: bottomTab = 1; if (sheet) sheetTab = 3; break;
    case M_STATUS: s.hideStatus = s.hideStatus ? 0 : 1; dirty = true; break;
    case M_HIDE: s.hideHud = 1; dirty = true; break;
    default: break;
  }
  (void)sc; (void)sel;
}

// a tap on a list row (Hierarchy or Project)
void UI::applyListPick(Scene& sc, int& sel) {
  if (pickWhich == 1) {
    if (pickRow == 1) sel = -2;                                   // the test player
    else if (pickRow >= 2 && pickRow - 2 < (int)sc.objs.size()) sel = pickRow - 2;
  } else if (pickWhich == 2) {
    const int nScr = (int)ed.fileNames.size();
    if (pickRow >= 1 && pickRow - 1 < nScr) {
      const std::string name = ed.fileNames[pickRow - 1];
      openCode(*this, name);
    } else {
      int mi = pickRow - (nScr + 2);
      if (mi >= 0 && mi < (int)modelNames.size()) {
        spawnModel = modelNames[mi];
        cmd = CMD_SPAWN_MODEL;
      }
    }
  }
}

// ---------------------------------------------------------------- docks
void UI::docksFrame(Settings& s, Scene& sc, int& sel, int w, int h) {
  // the strips next to the status bar / notch: plain background, no 3D
  dRect(v, 0, 0, (float)w, safeR.y, uc::bg);
  dRect(v, 0, safeR.y + safeR.h, (float)w, h - (safeR.y + safeR.h), uc::bg);
  dRect(v, 0, safeR.y, safeR.x, safeR.h, uc::bg);
  dRect(v, safeR.x + safeR.w, safeR.y, w - (safeR.x + safeR.w), safeR.h, uc::bg);

  if (docks) {
    if (hierR.w > 0) hierarchyPanel(hierR, sc, sel);
    if (inspR.w > 0) inspectorPanel(inspR, s, sc, sel);
    bottomDock(bottomR);
    if (hierR.w > 0) dRect(v, hierR.x + hierR.w - 3, hierR.y, 3, hierR.h, uc::line);
    if (inspR.w > 0) dRect(v, inspR.x, inspR.y, 3, inspR.h, uc::line);
  } else {
    if (sheetR.h > 0) {
      if (sheetTab == 0) hierarchyPanel(sheetR, sc, sel);
      else if (sheetTab == 1) inspectorPanel(sheetR, s, sc, sel);
      else {
        dRect(v, sheetR.x, sheetR.y, sheetR.w, sheetR.h, uc::panel);
        addHit(sheetR);
        tabHeader(sheetR, sheetTab == 2 ? "Project" : "Console");
        Rc c{sheetR.x, sheetR.y + fc.rr, sheetR.w, sheetR.h - fc.rr};
        if (sheetTab == 2) projectPanel(c); else consolePanel(c);
      }
      dRect(v, sheetR.x, sheetR.y, sheetR.w, 3, uc::line);
    }
    dRect(v, tabsR.x, tabsR.y, tabsR.w, tabsR.h, uc::header);
    addHit(tabsR);
    static const char* T[4] = {"Hierarchy", "Inspector", "Project", "Console"};
    const float tw = tabsR.w / 4;
    for (int i = 0; i < 4; i++) {
      Rc r{tabsR.x + i * tw + 2, tabsR.y + 3, tw - 4, tabsR.h - 6};
      if (button(r, T[i], sheetTab == i)) {
        sheetTab = sheetTab == i ? -1 : i;
        if (i == 2) { ed.refreshList(); modelNames = listModels(modelsDir); }
      }
    }
  }
  sceneHeader(sceneTabR);
  dOutline(v, sceneR.x, sceneR.y, sceneR.w, sceneR.h, 2, uc::line);
  statusBar();
}

void UI::sceneHeader(const Rc& r) {
  dRect(v, r.x, r.y, r.w, r.h, uc::header);
  addHit(r);
  const float tw = 7 * fc.cw;
  dRect(v, r.x, r.y, tw, r.h, uc::panel);
  dRect(v, r.x, r.y, tw, 3, uc::sel);
  dText(v, r.x + fc.cw, r.y + (r.h - fc.ch) / 2, "Scene", fc.fs, uc::text);
  Rc game{r.x + tw, r.y, 6 * fc.cw, r.h};
  dText(v, game.x + fc.cw, r.y + (r.h - fc.ch) / 2, "Game", fc.fs, uc::dim);
  if (fc.press && hitq(game)) { edit = false; paused = false; open = false; }
  const char* opts = "Shaded   2D   Gizmos";
  if (r.w > tw + game.w + dTW(opts, fc.fs) + 2 * fc.cw)
    dText(v, r.x + r.w - dTW(opts, fc.fs) - fc.cw, r.y + (r.h - fc.ch) / 2, opts, fc.fs, uc::dim);
}

void UI::hierarchyPanel(const Rc& r, Scene& sc, int& sel) {
  dRect(v, r.x, r.y, r.w, r.h, uc::panel);
  addHit(r);
  tabHeader(r, "Hierarchy");
  Rc plus{r.x + r.w - fc.rr - fc.gap, r.y + 3, fc.rr, fc.rr - 6};
  if (button(plus, "+") && justClosed != 10) openDrop(10, plus, *cur, sc, sel);

  Rc list{r.x, r.y + fc.rr, r.w, r.h - fc.rr};
  const int n = (int)sc.objs.size(), rows = n + 2;
  listArea(1, list, rows * fc.rr);
  const int selRow = sel == -2 ? 1 : (sel >= 0 ? sel + 2 : -1);
  for (int i = 0; i < rows; i++) {
    const float y = list.y + i * fc.rr - scroll[1];
    if (y < list.y - 0.5f || y + fc.rr > list.y + list.h + 0.5f) continue;
    if (i == selRow) dRect(v, r.x, y, r.w, fc.rr, uc::sel);
    else if (i % 2) dRect(v, r.x, y, r.w, fc.rr, uc::alt);
    const float ty = y + (fc.rr - fc.ch) / 2;
    if (i == 0) {   // the scene itself
      const float cx = r.x + fc.cw, cy = y + fc.rr / 2, k = fc.fs * 3;
      dTri(v, cx - k, cy - k / 2, cx + k, cy - k / 2, cx, cy + k, uc::text);
      dText(v, r.x + 2 * fc.cw, ty, "SampleScene", fc.fs, uc::white);
      continue;
    }
    const Obj* o = i >= 2 ? &sc.objs[i - 2] : nullptr;
    const float* c = o ? o->col : sc.player.col;
    const float col[4] = {c[0], c[1], c[2], 1};
    const float ix = r.x + 3 * fc.cw, is = fc.ch * 0.6f, iy = y + (fc.rr - is) / 2;
    if (o && o->type == "sphere") dCircle(v, ix + is / 2, iy + is / 2, is / 2, col);
    else dRect(v, ix, iy, is, is, col);
    dTextClip(v, ix + is + fc.cw, ty, o ? o->name.c_str() : "Test Player", fc.fs, uc::text, r.x + r.w - (ix + is + fc.cw));
  }
}

void UI::inspectorPanel(const Rc& r, Settings& s, Scene& sc, int sel) {
  dRect(v, r.x, r.y, r.w, r.h, uc::panel);
  addHit(r);
  tabHeader(r, "Inspector");
  Obj* o = (sel >= 0 && sel < (int)sc.objs.size()) ? &sc.objs[sel] : nullptr;
  const bool pl = sel == -2;
  const float cw = fc.cw, pad = fc.pad, gap = fc.gap, ch = fc.ch;
  const float x0 = r.x + pad, iw = r.w - 2 * pad, bottom = r.y + r.h;
  const float ih = ch + gap, sp = gap / 2, labelW = 8.5f * cw;
  float y = r.y + fc.rr + gap;
  auto fits = [&](float hgt) { return y + hgt <= bottom + 0.5f; };
  auto label = [&](const char* t) { dTextClip(v, x0, y + (ih - ch) / 2, t, fc.fs, uc::text, labelW - gap); };

  if (!o && !pl) {
    const char* t = "Nothing selected";
    dText(v, r.x + (r.w - dTW(t, fc.fs)) / 2, y + ch, t, fc.fs, uc::dim);
    return;
  }

  // name row: active checkbox + name box
  if (fits(ih)) {
    dRect(v, x0, y + (ih - ch) / 2, ch, ch, uc::field);
    const float tx = x0 + ch / 2, ty = y + ih / 2, k = ch * 0.3f;
    dLine(v, tx - k, ty, tx - k / 4, ty + k * 0.8f, fc.fs, uc::white);
    dLine(v, tx - k / 4, ty + k * 0.8f, tx + k, ty - k * 0.8f, fc.fs, uc::white);
    dRect(v, x0 + ch + gap, y, iw - ch - gap, ih, uc::field);
    dTextClip(v, x0 + ch + 2 * gap, y + (ih - ch) / 2, pl ? "Test Player" : o->name.c_str(), fc.fs, uc::white, iw - ch - 3 * gap);
    y += ih + sp;
  }
  if (fits(ih)) {
    dText(v, x0, y + (ih - ch) / 2, pl ? "Tag  Player" : "Tag  Untagged", fc.fs, uc::dim);
    dText(v, x0 + iw / 2, y + (ih - ch) / 2, "Layer  Default", fc.fs, uc::dim);
    y += ih + sp;
  }

  // three number boxes in a row, labelled X Y Z
  auto vec = [&](int id, const char* name, float* a, float step, float lo, float hi) {
    if (!fits(ih)) return;
    label(name);
    const float fw = (iw - labelW - 2 * gap) / 3;
    static const char* AX[3] = {"X", "Y", "Z"};
    const float* AC[3] = {uc::axX, uc::axY, uc::axZ};
    for (int i = 0; i < 3; i++)
      field(id + i, {x0 + labelW + i * (fw + gap), y, fw, ih}, AX[i], AC[i], a[i], step, lo, hi);
    y += ih + sp;
  };

  // color: swatch, 12 presets, R G B
  auto color = [&](float* col) {
    if (fits(ih)) {
      label("Color");
      const float c[4] = {col[0], col[1], col[2], 1};
      dRect(v, x0 + labelW, y, iw - labelW, ih, c);
      dOutline(v, x0 + labelW, y, iw - labelW, ih, 2, uc::line);
      y += ih + sp;
    }
    if (fits(ih)) {
      const float sw = (iw - 11 * sp) / 12;
      for (int i = 0; i < 12; i++) {
        const float* pc = paletteColor(i);
        const float c[4] = {pc[0], pc[1], pc[2], 1};
        Rc q{x0 + i * (sw + sp), y, sw, ih};
        addHit(q);
        dRect(v, q.x, q.y, q.w, q.h, c);
        if (fc.press && hitq(q)) { col[0] = pc[0]; col[1] = pc[1]; col[2] = pc[2]; }
      }
      y += ih + sp;
    }
    if (fits(ih)) {
      label("RGB");
      const float fw = (iw - labelW - 2 * gap) / 3;
      static const char* N[3] = {"R", "G", "B"};
      const float* AC[3] = {uc::axX, uc::axY, uc::axZ};
      for (int i = 0; i < 3; i++)
        field(40 + i, {x0 + labelW + i * (fw + gap), y, fw, ih}, N[i], AC[i], col[i], 0.004f, 0, 1, 1);
      y += ih + sp;
    }
  };
  auto head = [&](const char* title, bool& st) {
    if (!fits(ih)) return false;
    bool isOpen = foldout({r.x, y, r.w, ih}, title, st);
    y += ih + sp;
    return isOpen;
  };

  if (pl) {
    if (head("Transform (spawn point)", foldT)) vec(10, "Position", sc.player.spawn, 0.03f, -50, 50);
    if (head("Player Controller", foldP)) {
      if (fits(ih)) {
        label("Model");
        static const char* MN[3] = {"Capsule", "Block", "Egg"};
        float mx = x0 + labelW;
        for (int i = 0; i < 3; i++) {
          Rc b{mx, y, dTW(MN[i], fc.fs) + 1.5f * cw, ih};
          if (button(b, MN[i], sc.player.model == i)) sc.player.model = i;
          mx += b.w + sp;
        }
        y += ih + sp;
      }
      if (fits(ih)) { label("Speed"); field(30, {x0 + labelW, y, iw - labelW, ih}, "", nullptr, sc.player.speed, 0.03f, 1, 12); y += ih + sp; }
      if (fits(ih)) { label("Jump"); field(31, {x0 + labelW, y, iw - labelW, ih}, "", nullptr, sc.player.jump, 0.03f, 3, 14); y += ih + sp; }
    }
    if (head("Mesh Renderer", foldR)) color(sc.player.col);
    return;
  }

  if (head("Transform", foldT)) {
    vec(10, "Position", o->pos, 0.03f, -50, 50);
    if (fits(ih)) {   // blocks turn around the Y axis only
      label("Rotation");
      const float fw = (iw - labelW - 2 * gap) / 3;
      float zero = 0;
      field(20, {x0 + labelW, y, fw, ih}, "X", uc::axX, zero, 0, 0, 0, 0, false);
      field(21, {x0 + labelW + fw + gap, y, fw, ih}, "Y", uc::axY, o->rot, 0.7f, -360, 360);
      field(22, {x0 + labelW + 2 * (fw + gap), y, fw, ih}, "Z", uc::axZ, zero, 0, 0, 0, 0, false);
      y += ih + sp;
    }
    vec(13, "Scale", o->scl, 0.02f, 0.1f, 40);
  }
  if (head("Mesh Renderer", foldR)) {
    if (fits(ih)) {
      label("Mesh");
      Rc b{x0 + labelW, y, iw - labelW, ih};
      if (o->type.compare(0, 4, "glb:") == 0) {
        button(b, o->type.substr(4).c_str(), false, nullptr, false);
      } else if (button(b, o->type == "sphere" ? "Sphere" : "Cube")) {
        o->type = o->type == "sphere" ? "cube" : "sphere";
      }
      y += ih + sp;
    }
    color(o->col);
  }
  if (head("Behavior (Script)", foldS)) {
    if (fits(ih)) {
      label("Behavior");
      const int pre = presetOf(sc, o->name);
      Rc b{x0 + labelW, y, iw - labelW, ih};
      if (button(b, presetName(pre), pre != 0)) setPreset(sc, o->name, pre >= 7 ? 0 : (pre + 1) % 7);
      y += ih + sp;
    }
    if (fits(ih)) {
      if (button({x0, y, iw, ih}, "Open Script Editor")) openCode(*this, "");
      y += ih + sp;
    }
  }
  (void)s;
}

void UI::bottomDock(const Rc& r) {
  if (r.w <= 0) return;
  dRect(v, r.x, r.y, r.w, r.h, uc::panel);
  addHit(r);
  dRect(v, r.x, r.y, r.w, fc.rr, uc::header);
  dRect(v, r.x, r.y, r.w, 3, uc::line);
  static const char* T[2] = {"Project", "Console"};
  float x = r.x;
  for (int i = 0; i < 2; i++) {
    Rc t{x, r.y, dTW(T[i], fc.fs) + 2 * fc.cw, fc.rr};
    if (bottomTab == i) { dRect(v, t.x, t.y, t.w, t.h, uc::panel); dRect(v, t.x, t.y, t.w, 3, uc::sel); }
    dText(v, t.x + fc.cw, t.y + (fc.rr - fc.ch) / 2, T[i], fc.fs, bottomTab == i ? uc::text : uc::dim);
    if (fc.press && hitq(t)) { bottomTab = i; if (i == 0) { ed.refreshList(); modelNames = listModels(modelsDir); } }
    x += t.w;
  }
  Rc c{r.x, r.y + fc.rr, r.w, r.h - fc.rr};
  if (bottomTab == 0) projectPanel(c); else consolePanel(c);
}

void UI::projectPanel(const Rc& c) {
  if (--projTimer <= 0) { ed.refreshList(); modelNames = listModels(modelsDir); projTimer = 120; }
  const int nScr = (int)ed.fileNames.size();
  const int nMod = (int)modelNames.size();
  const int rows = 1 + nScr + 1 + nMod;
  listArea(2, c, rows * fc.rr);
  const float FOLDER[4] = {0.78f, 0.66f, 0.38f, 1};
  const float impW = dTW("Import", fc.fs) + 2 * fc.pad;
  for (int i = 0; i < rows; i++) {
    const float y = c.y + i * fc.rr - scroll[2];
    if (y < c.y - 0.5f || y + fc.rr > c.y + c.h + 0.5f) continue;
    const float ty = y + (fc.rr - fc.ch) / 2;
    if (i == 0) {
      const float ix = c.x + fc.cw, is = fc.ch * 0.7f;
      dRect(v, ix, y + (fc.rr - is) / 2, is * 0.5f, is * 0.25f, FOLDER);
      dRect(v, ix, y + (fc.rr - is) / 2 + is * 0.2f, is * 1.2f, is * 0.75f, FOLDER);
      dTextClip(v, ix + is * 1.2f + fc.cw, ty, "Assets > Scripts", fc.fs, uc::dim, c.w - impW - 6 * fc.cw);
      Rc imp{c.x + c.w - impW - fc.gap, y + 3, impW, fc.rr - 6};
      if (button(imp, "Import", true, uc::sel)) { cmd = CMD_IMPORT; listPressing = false; }
      continue;
    }
    if (i <= nScr) {
      if (i % 2 == 0) dRect(v, c.x, y, c.w, fc.rr, uc::alt);
      const std::string& kind = (i - 1 < (int)ed.fileKind.size()) ? ed.fileKind[i - 1] : std::string("SCRIPT");
      const float* col = kind == "SERVER" ? uc::axY : kind == "CLIENT" ? uc::axZ : kind == "TABLE" ? uc::warn : uc::dim;
      const float ix = c.x + 3 * fc.cw, iw2 = fc.ch * 0.65f, ih2 = fc.ch * 0.8f, iy = y + (fc.rr - ih2) / 2;
      dRect(v, ix, iy, iw2, ih2, uc::text);          // little script page
      dRect(v, ix + 3, iy + ih2 * 0.45f, iw2 - 6, ih2 * 0.45f, col);
      const float nx = ix + iw2 + fc.cw;
      dTextClip(v, nx, ty, ed.fileNames[i - 1].c_str(), fc.fs, uc::text, c.x + c.w - nx);
      continue;
    }
    if (i == nScr + 1) {
      const float ix = c.x + fc.cw, is = fc.ch * 0.7f;
      dRect(v, ix, y + (fc.rr - is) / 2, is * 0.5f, is * 0.25f, FOLDER);
      dRect(v, ix, y + (fc.rr - is) / 2 + is * 0.2f, is * 1.2f, is * 0.75f, FOLDER);
      dTextClip(v, ix + is * 1.2f + fc.cw, ty, "Assets > Models (.glb, .obj, .fbx)", fc.fs, uc::dim, c.w - 5 * fc.cw);
      continue;
    }
    int mi = i - (nScr + 2);
    if (mi % 2 == 1) dRect(v, c.x, y, c.w, fc.rr, uc::alt);
    const float ix = c.x + 3 * fc.cw, is = fc.ch * 0.65f, iy = y + (fc.rr - is) / 2;
    dRect(v, ix, iy, is, is, uc::axZ);
    dOutline(v, ix, iy, is, is, 2, uc::white);
    const float nx = ix + is + fc.cw;
    dTextClip(v, nx, ty, modelNames[mi].c_str(), fc.fs, uc::text, c.x + c.w - nx);
  }
}

void UI::consolePanel(const Rc& c) {
  const float bh = fc.rr - 6;
  Rc clear{c.x + fc.gap, c.y + 3, 7 * fc.cw, bh};
  if (button(clear, "Clear")) { logText.clear(); logKind.clear(); logCount.clear(); scroll[3] = 0; }
  int n[3] = {0, 0, 0};
  for (size_t i = 0; i < logKind.size(); i++) n[logKind[i] < 0 || logKind[i] > 2 ? 0 : logKind[i]] += logCount[i];
  float rx = c.x + c.w - fc.gap;
  const float* KC[3] = {uc::text, uc::warn, uc::err};
  for (int k = 2; k >= 0; k--) {   // message / warning / error counters
    char b[12];
    snprintf(b, sizeof b, "%d", std::min(n[k], 999));
    rx -= dTW(b, fc.fs);
    dText(v, rx, c.y + 3 + (bh - fc.ch) / 2, b, fc.fs, uc::text);
    rx -= fc.ch * 0.6f;
    dCircle(v, rx + fc.ch * 0.2f, c.y + 3 + bh / 2, fc.ch * 0.25f, KC[k]);
    rx -= fc.cw;
  }

  Rc list{c.x, c.y + fc.rr, c.w, c.h - fc.rr};
  const int maxc = std::max(8, (int)((list.w - 7 * fc.cw) / fc.cw));
  std::vector<std::vector<std::string>> wrapped;
  float content = 0;
  const float lh = fc.ch + 2;
  for (const std::string& m : logText) {
    std::vector<std::string> lines;
    std::string cur2;
    for (char ch2 : m) {
      if (ch2 == '\n') { lines.push_back(cur2); cur2.clear(); continue; }
      cur2 += ch2;
      if ((int)cur2.size() >= maxc) { lines.push_back(cur2); cur2.clear(); }
    }
    if (!cur2.empty() || lines.empty()) lines.push_back(cur2);
    content += lines.size() * lh + fc.gap;
    wrapped.push_back(lines);
  }
  if (logDirty) { scroll[3] = content; logDirty = false; }   // jump to the newest message
  listArea(3, list, content);
  float y = list.y - scroll[3];
  for (size_t i = 0; i < wrapped.size(); i++) {
    const float eh = wrapped[i].size() * lh + fc.gap;
    const float top = std::max(y, list.y), bot = std::min(y + eh, list.y + list.h);
    if (bot > top && i % 2) dRect(v, list.x, top, list.w, bot - top, uc::alt);
    const int kind = logKind[i] < 0 || logKind[i] > 2 ? 0 : logKind[i];
    const float ly0 = y + fc.gap / 2;
    if (ly0 >= list.y - 0.5f && ly0 + fc.ch <= list.y + list.h + 0.5f) {
      dCircle(v, list.x + 2 * fc.cw, ly0 + fc.ch / 2, fc.ch * 0.25f, KC[kind]);
      if (logCount[i] > 1) {
        char b[12];
        snprintf(b, sizeof b, "%d", std::min(logCount[i], 999));
        dText(v, list.x + list.w - dTW(b, fc.fs) - fc.cw, ly0, b, fc.fs, uc::dim);
      }
    }
    for (size_t k = 0; k < wrapped[i].size(); k++) {
      const float ly = ly0 + k * lh;
      if (ly < list.y - 0.5f || ly + fc.ch > list.y + list.h + 0.5f) continue;
      dText(v, list.x + 4 * fc.cw, ly, wrapped[i][k].c_str(), fc.fs, kind == 2 ? uc::err : kind == 1 ? uc::warn : uc::text);
    }
    y += eh;
  }
}

void UI::statusBar() {
  dRect(v, statusR.x, statusR.y, statusR.w, statusR.h, uc::header);
  dRect(v, statusR.x, statusR.y, statusR.w, 2, uc::line);
  addHit(statusR);
  if (logText.empty()) return;
  std::string m = logText.back();
  for (char& ch2 : m) if (ch2 == '\n') ch2 = ' ';
  dTextClip(v, statusR.x + fc.cw, statusR.y + (statusR.h - fc.ch) / 2, m.c_str(), fc.fs,
            logKind.back() == 2 ? uc::err : uc::dim, statusR.w - 2 * fc.cw);
}

// the small X Y Z compass in the top right of the Scene view
void UI::axisGizmo() {
  const float R = 17.f * fc.fs;
  if (sceneR.w < 5 * R || sceneR.h < 4 * R) return;
  const float cx = sceneR.x + sceneR.w - R - fc.cw, cy = sceneR.y + R + fc.pad;
  const float cyw = cosf(camYaw), syw = sinf(camYaw), cp = cosf(camPitch), sp = sinf(camPitch);
  const float f[3] = {-syw * cp, sp, -cyw * cp}, rt[3] = {cyw, 0, -syw};
  const float up[3] = {rt[1] * f[2] - rt[2] * f[1], rt[2] * f[0] - rt[0] * f[2], rt[0] * f[1] - rt[1] * f[0]};
  struct A { float x, y, d; int axis, sign; };
  A a[6];
  for (int i = 0; i < 6; i++) {
    const int ax = i / 2, sg = i % 2 ? -1 : 1;
    a[i] = {rt[ax] * sg, up[ax] * sg, f[ax] * sg, ax, sg};
  }
  std::sort(a, a + 6, [](const A& p, const A& q) { return p.d > q.d; });   // far ones first
  const float* AC[3] = {uc::axX, uc::axY, uc::axZ};
  static const char* N[3] = {"x", "y", "z"};
  for (const A& k : a) {
    const float tx = cx + k.x * R * 0.72f, ty = cy - k.y * R * 0.72f;
    if (k.sign > 0) {
      dLine(v, cx, cy, tx, ty, fc.fs * 1.6f, AC[k.axis]);
      dCircle(v, tx, ty, fc.fs * 4.2f, AC[k.axis]);
      dText(v, tx - 4 * fc.fs * 0.75f, ty - 6 * fc.fs * 0.75f, N[k.axis], fc.fs * 0.75f, uc::line);
    } else {
      const float g[4] = {0.75f, 0.75f, 0.75f, 0.6f};
      dCircle(v, tx, ty, fc.fs * 2.4f, g);
    }
  }
  dRect(v, cx - fc.fs * 2, cy - fc.fs * 2, fc.fs * 4, fc.fs * 4, uc::text);
}
