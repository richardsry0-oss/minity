// In-app ZyoSlash+ code editor: text area with syntax colors + our own on-screen keyboard.
// Scripts you save live on the phone (override the built-in ones with the same name,
// brand-new .zyo files load automatically).
#include "engine.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <android/asset_manager.h>

static std::string lowerS(std::string s) { for (char& c : s) c = (char)tolower((unsigned char)c); return s; }

static bool readFile(const std::string& path, std::string& out) {
  FILE* f = fopen(path.c_str(), "rb");
  if (!f) return false;
  char buf[2048];
  size_t n;
  out.clear();
  while ((n = fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
  fclose(f);
  return true;
}

static bool endsZyo(const std::string& s) { return s.size() > 4 && s.compare(s.size() - 4, 4, ".zyo") == 0; }

// ---------- syntax colors ----------
enum { C_TXT = 0, C_KEY, C_STR, C_COM, C_NUM, C_BUILT };

static void highlight(const std::string& s, std::vector<unsigned char>& cls) {
  static const char* KEY[] = {"call", "callfunction", "gamegetfunction", "if", "then", "else", "elseif", "end",
                              "repeat", "loopwhile", "count", "from", "to", "recipe", "answer", "return", "and", "or", "not", "true", "false", "nil", "createobject",
                              "controltablescript", "serverscript", "clientscript"};
  static const char* BUILT[] = {"player", "world", "hit", "time", "deltatime", "pi", "print", "message", "random",
                                "randomint", "sin", "cos", "abs", "floor", "ceil", "round", "sqrt", "min", "max",
                                "clamp", "tostring", "tonumber", "distance", "gettable", "hover", "fireserver", "fireclient",
                                "eventname", "eventvalue", "localplayer"};
  cls.assign(s.size(), C_TXT);
  size_t i = 0, n = s.size();
  while (i < n) {
    char c = s[i];
    if (c == '-' && i + 1 < n && s[i + 1] == '-') { for (size_t k = i; k < n; k++) cls[k] = C_COM; break; }
    if (c == '"') {
      size_t j = i + 1;
      while (j < n && s[j] != '"') { if (s[j] == '\\') j++; j++; }
      if (j < n) j++;
      for (size_t k = i; k < std::min(j, n); k++) cls[k] = C_STR;
      i = j;
      continue;
    }
    if (isdigit((unsigned char)c)) {
      size_t j = i;
      while (j < n && (isdigit((unsigned char)s[j]) || s[j] == '.')) j++;
      for (size_t k = i; k < j; k++) cls[k] = C_NUM;
      i = j;
      continue;
    }
    if (isalpha((unsigned char)c) || c == '_') {
      size_t j = i;
      while (j < n && (isalnum((unsigned char)s[j]) || s[j] == '_')) j++;
      std::string w = lowerS(s.substr(i, j - i));
      unsigned char k = C_TXT;
      for (const char* x : KEY) if (w == x) k = C_KEY;
      for (const char* x : BUILT) if (w == x) k = C_BUILT;
      for (size_t q = i; q < j; q++) cls[q] = k;
      i = j;
      continue;
    }
    i++;
  }
}

// what kind of script is this? (its first real line says)
static std::string kindOfText(const std::string& txt) {
  size_t i = 0;
  while (i < txt.size()) {
    size_t e = txt.find('\n', i);
    if (e == std::string::npos) e = txt.size();
    std::string line = txt.substr(i, e - i);
    i = e + 1;
    size_t a = line.find_first_not_of(" \t\r");
    if (a == std::string::npos) continue;
    line = line.substr(a);
    if (line.compare(0, 2, "--") == 0) continue;
    size_t b = line.find_first_of(" \t\r");
    std::string w = lowerS(line.substr(0, b));
    if (w == "serverscript") return "SERVER";
    if (w == "clientscript") return "CLIENT";
    if (w == "controltablescript") return "TABLE";
    return "SCRIPT";
  }
  return "SCRIPT";
}

// ---------- files ----------
void CodeEditor::refreshList() {
  fileNames.clear();
  fileUser.clear();
  if (useAssets && am) {
    AAssetDir* d = AAssetManager_openDir(am, "");
    if (d) {
      const char* nm;
      while ((nm = AAssetDir_getNextFileName(d)) != nullptr)
        if (endsZyo(nm)) { fileNames.push_back(nm); fileUser.push_back(0); }
      AAssetDir_close(d);
    }
  }
  if (!dir.empty()) {
    DIR* d = opendir(dir.c_str());
    if (d) {
      while (dirent* e = readdir(d)) {
        std::string nm = e->d_name;
        if (!endsZyo(nm)) continue;
        bool found = false;
        for (size_t i = 0; i < fileNames.size(); i++) if (fileNames[i] == nm) { fileUser[i] = 1; found = true; }
        if (!found) { fileNames.push_back(nm); fileUser.push_back(1); }
      }
      closedir(d);
    }
  }
  // sort by name (keep the two lists in step)
  std::vector<size_t> ord(fileNames.size());
  for (size_t i = 0; i < ord.size(); i++) ord[i] = i;
  std::sort(ord.begin(), ord.end(), [&](size_t a, size_t b) { return lowerS(fileNames[a]) < lowerS(fileNames[b]); });
  std::vector<std::string> n2;
  std::vector<char> u2;
  for (size_t i : ord) { n2.push_back(fileNames[i]); u2.push_back(fileUser[i]); }
  fileNames = n2;
  fileUser = u2;
  fileKind.clear();
  for (size_t i = 0; i < fileNames.size(); i++) {
    std::string txt;
    bool ok = !dir.empty() && readFile(dir + "/" + fileNames[i], txt);
    if (!ok && useAssets && am) {
      AAsset* a = AAssetManager_open(am, fileNames[i].c_str(), AASSET_MODE_BUFFER);
      if (a) { txt.assign((const char*)AAsset_getBuffer(a), AAsset_getLength(a)); AAsset_close(a); }
    }
    fileKind.push_back(kindOfText(txt));
  }
}

// ---------- phone keyboard setting ----------
void CodeEditor::loadConfig() {
  std::string path = !cfgPath.empty() ? cfgPath : (dir.empty() ? "" : dir + "/kb2.cfg");
  std::string t;
  if (!path.empty() && readFile(path, t) && !t.empty()) phoneKb = (t[0] == '1');   // kb2: everyone starts on the phone keyboard
}

void CodeEditor::saveConfig() {
  std::string path = !cfgPath.empty() ? cfgPath : (dir.empty() ? "" : dir + "/kb2.cfg");
  if (path.empty()) return;
  size_t sl = path.rfind('/');
  if (sl != std::string::npos) mkdir(path.substr(0, sl).c_str(), 0755);
  FILE* f = fopen(path.c_str(), "wb");
  if (!f) return;
  fputs(phoneKb ? "1" : "0", f);
  fclose(f);
}

void CodeEditor::opened() {          // the editor was just opened
  showAdd = false;
  if (phoneKb) kbReq = 1;
}

void CodeEditor::openFile(const std::string& name) {
  std::string txt;
  bool ok = !dir.empty() && readFile(dir + "/" + name, txt);
  if (!ok && useAssets && am) {
    AAsset* a = AAssetManager_open(am, name.c_str(), AASSET_MODE_BUFFER);
    if (a) { txt.assign((const char*)AAsset_getBuffer(a), AAsset_getLength(a)); AAsset_close(a); }
  }
  lines.clear();
  std::string cur;
  for (char c : txt) {
    if (c == '\n') { lines.push_back(cur); cur.clear(); }
    else if (c != '\r') cur += c;
  }
  if (!cur.empty() || lines.empty()) lines.push_back(cur);
  fileName = name;
  cl = cc = 0; scrollY = 0; colOff = 0; errLine = -1;
  dirty = false; showFiles = false; follow = true;
  status.clear();
}

void CodeEditor::save() {
  if (fileName.empty() || dir.empty()) return;
  mkdir(dir.c_str(), 0755);
  FILE* f = fopen((dir + "/" + fileName).c_str(), "wb");
  if (!f) { status = "COULD NOT SAVE"; return; }
  for (const std::string& l : lines) { fwrite(l.data(), 1, l.size(), f); fputc('\n', f); }
  fclose(f);
  dirty = false;
  status = "SAVED " + fileName;
}

void CodeEditor::newScript(int kind) {
  refreshList();
  static const char* BASE[3] = {"ServerScript", "ClientScript", "ControlTablescript"};
  if (kind < 0 || kind > 2) kind = 0;
  int n = 1;
  for (;; n++) {
    std::string nm = std::string(BASE[kind]) + std::to_string(n) + ".zyo";
    bool used = false;
    for (const std::string& f : fileNames) if (f == nm) used = true;
    if (!used) break;
  }
  fileName = std::string(BASE[kind]) + std::to_string(n) + ".zyo";
  if (kind == 0)
    lines = {"ServerScript", "-- The world and its rules.", "", "GameGetFunction:LoopOne", "    Print(\"ServerScript started\")", "End",
             "", "GameGetFunction:OnServerEvent    -- messages from a ClientScript (EventName, EventValue)", "End"};
  else if (kind == 1)
    lines = {"ClientScript", "-- What the player does: taps, clicks, hover.", "", "GameGetFunction:Clicked", "    Print(\"You tapped \" .. Hit.Name)", "End"};
  else
    lines = {"ControlTablescript", "-- Shared data. Other scripts read it with:  GetTable = ControlTablescript", "Call Example = \"hello\""};
  cl = cc = 0; scrollY = 0; colOff = 0; errLine = -1; showFiles = false; showAdd = false; follow = true;
  save();
  status = "ADDED " + fileName;
}

void CodeEditor::deleteUser(const std::string& name) {
  if (!dir.empty()) remove((dir + "/" + name).c_str());
  refreshList();
  if (name == fileName) {
    if (useAssets) openFile(name);   // shows the built-in version again (or an empty file)
    else if (!fileNames.empty()) openFile(fileNames[0]);
    else {
      fileName.clear();
      lines = {""};
      cl = cc = 0; scrollY = 0; colOff = 0; errLine = -1;
      dirty = false; follow = true;
      status = "DELETED " + name;
    }
  }
}

void CodeEditor::setError(const std::string& e) {
  // "ZYO Main.zyo line 5\nmessage"
  errLine = -1;
  size_t p = e.find(" line ");
  if (p == std::string::npos) { status = e; return; }
  std::string file = e.substr(4, p - 4);
  int ln = atoi(e.c_str() + p + 6);
  size_t nl = e.find('\n');
  status = "LINE " + std::to_string(ln) + ": " + (nl == std::string::npos ? "" : e.substr(nl + 1));
  if (file == fileName) errLine = ln - 1;
}

// ---------- editing ----------
static int indentOf(const std::string& s) { int n = 0; while (n < (int)s.size() && s[n] == ' ') n++; return n; }

void CodeEditor::enter() {
  std::string& cur = lines[cl];
  {   // a finished "End" / "Else" line steps back out one level
    std::string t = lowerS(cur.substr(indentOf(cur)));
    if (cc == (int)cur.size() && (t == "end" || t.compare(0, 4, "else") == 0)) {
      int rm = std::min(4, indentOf(cur));
      cur.erase(0, rm);
      cc -= rm;
    }
  }
  std::string before = cur.substr(0, cc), after = cur.substr(cc);
  int ind = indentOf(before);
  std::string first = lowerS(before.substr(ind));
  size_t sp = first.find_first_of(" (:");
  std::string kw = first.substr(0, sp);
  if (kw == "gamegetfunction" || kw == "recipe" || kw == "if" || kw == "elseif" || kw == "else" ||
      kw == "repeat" || kw == "loopwhile" || kw == "count") ind += 4;
  cur = before;
  lines.insert(lines.begin() + cl + 1, std::string(ind, ' ') + after);
  cl++;
  cc = ind;
  dirty = true; follow = true; status.clear();
}

void CodeEditor::typeStr(const std::string& s) {
  for (char c : s) {
    if (c == '\n') { enter(); continue; }
    lines[cl].insert(cc, 1, c);
    cc++;
  }
  dirty = true; follow = true; status.clear();
}

void CodeEditor::backspace() {
  if (cc > 0) { lines[cl].erase(cc - 1, 1); cc--; }
  else if (cl > 0) {
    cc = (int)lines[cl - 1].size();
    lines[cl - 1] += lines[cl];
    lines.erase(lines.begin() + cl);
    cl--;
  } else return;
  dirty = true; follow = true; status.clear();
}

// what the phone keyboard typed. Smart quotes and dashes become plain ones, so code never breaks.
void CodeEditor::typedText(const std::string& s) {
  for (size_t i = 0; i < s.size(); i++) {
    unsigned char c = (unsigned char)s[i];
    if (c == '\b') backspace();
    else if (c == '\n') enter();
    else if (c == '\r') continue;
    else if (c == '\t') typeStr("    ");
    else if (c >= 32 && c < 127) typeStr(std::string(1, (char)c));
    else if (c == 0xE2 && i + 2 < s.size()) {   // “ ” ‘ ’ – — …
      unsigned char a = (unsigned char)s[i + 1], b = (unsigned char)s[i + 2];
      if (a == 0x80 && (b == 0x9C || b == 0x9D)) typeStr("\"");
      else if (a == 0x80 && (b == 0x98 || b == 0x99)) typeStr("'");
      else if (a == 0x80 && (b == 0x93 || b == 0x94)) typeStr("-");
      else if (a == 0x80 && b == 0xA6) typeStr("...");
      i += 2;
    } else if (c >= 0xC0) {                     // some other symbol: skip its bytes
      int extra = c >= 0xF0 ? 3 : (c >= 0xE0 ? 2 : 1);
      i += extra;
    }
  }
}

void CodeEditor::moveV(int d) {
  int nl = std::min((int)lines.size() - 1, std::max(0, cl + d));
  cl = nl;
  cc = std::min(cc, (int)lines[cl].size());
  follow = true;
}

void CodeEditor::delForward() {
  if (cc < (int)lines[cl].size()) lines[cl].erase(cc, 1);
  else if (cl + 1 < (int)lines.size()) { lines[cl] += lines[cl + 1]; lines.erase(lines.begin() + cl + 1); }
  else return;
  dirty = true; follow = true; status.clear();
}

void CodeEditor::moveH(int d) {
  if (d < 0) { if (cc > 0) cc--; else if (cl > 0) { cl--; cc = (int)lines[cl].size(); } }
  else { if (cc < (int)lines[cl].size()) cc++; else if (cl + 1 < (int)lines.size()) { cl++; cc = 0; } }
  follow = true;
}

void CodeEditor::press(const CKey& k) {
  switch (k.type) {
    case K_CHAR: {
      char c = k.c;
      if (!symbols && shift && isalpha((unsigned char)c)) c = (char)toupper((unsigned char)c);
      typeStr(std::string(1, c));
      shift = false;
      break;
    }
    case K_SHIFT: shift = !shift; break;
    case K_BACK: backspace(); break;
    case K_ENTER: enter(); break;
    case K_LEFT: moveH(-1); break;
    case K_RIGHT: moveH(1); break;
    case K_SYM: symbols = !symbols; break;
    case K_SNIP: typeStr(k.text); break;
    case K_SAVE: save(); break;
    case K_RUN: save(); cmd = ED_RUN; break;
    case K_CLOSE: if (dirty) save(); open = false; showFiles = false; showAdd = false; kbReq = 2; break;
    case K_FILES:
      if (dirty) save();
      refreshList();
      showFiles = !showFiles;
      break;
    case K_OPEN: if (dirty) save(); if (k.idx >= 0 && k.idx < (int)fileNames.size()) openFile(fileNames[k.idx]); break;
    case K_DEL: if (k.idx >= 0 && k.idx < (int)fileNames.size()) deleteUser(fileNames[k.idx]); break;
    case K_NEW: if (dirty) save(); newScript(0); break;
    case K_ADD: if (dirty) save(); showAdd = !showAdd; break;                       // the "+" button
    case K_ADD_SERVER: if (dirty) save(); newScript(0); if (phoneKb) kbReq = 1; break;
    case K_ADD_CLIENT: if (dirty) save(); newScript(1); if (phoneKb) kbReq = 1; break;
    case K_ADD_TABLE: if (dirty) save(); newScript(2); if (phoneKb) kbReq = 1; break;
    case K_KB:
      phoneKb = !phoneKb;
      kbReq = phoneKb ? 1 : 2;
      saveConfig();
      status = phoneKb ? "PHONE KEYBOARD" : "BUILT-IN KEYBOARD";
      break;
    default: break;
  }
}

// ---------- touch ----------
void CodeEditor::down(int id, float x, float y) {
  if (showAdd) {   // tapping anywhere that is not a menu item closes the "+" menu
    bool onMenu = false;
    for (const CKey& k : keys)
      if ((k.type == K_ADD || k.type == K_ADD_SERVER || k.type == K_ADD_CLIENT || k.type == K_ADD_TABLE) &&
          x >= k.x && x <= k.x + k.w && y >= k.y && y <= k.y + k.h) onMenu = true;
    if (!onMenu) showAdd = false;
  }
  for (size_t ki = keys.size(); ki-- > 0;) {
    const CKey k = keys[ki];
    if (x >= k.x && x <= k.x + k.w && y >= k.y && y <= k.y + k.h) {
      press(k);
      if (k.type == K_BACK || k.type == K_LEFT || k.type == K_RIGHT || (k.type == K_CHAR && k.c == ' ')) {
        heldId = id; heldKey = k; heldTime = 0; repeatTime = 0;
      }
      return;
    }
  }
  if (!showFiles && scrollId < 0 && x >= tx && x <= tx + tw && y >= ty && y <= ty + th) {
    scrollId = id; downX = x; downY = y; scrollStart = scrollY; colStart = colOff; moved = false;
  }
}

void CodeEditor::move(int id, float x, float y) {
  if (id != scrollId) return;
  if (fabsf(x - downX) > 14 || fabsf(y - downY) > 14) moved = true;
  if (moved) {
    scrollY = scrollStart - (y - downY);
    colOff = std::max(0, colStart - (int)((x - downX) / std::max(1.f, charW)));
    follow = false;
  }
}

void CodeEditor::up(int id) {
  if (id == heldId) heldId = -1;
  if (id == scrollId) {
    if (!moved) {   // a tap puts the cursor there
      int li = (int)floorf((downY - ty + scrollY) / std::max(1.f, lineH));
      li = std::min((int)lines.size() - 1, std::max(0, li));
      int col = (int)floorf((downX - tx - gutter) / std::max(1.f, charW) + colOff + 0.5f);
      cl = li;
      cc = std::min((int)lines[cl].size(), std::max(0, col));
      if (phoneKb) kbReq = 1;      // tapping the text brings the phone keyboard up
    }
    scrollId = -1;
  }
}

// ---------- drawing ----------
void CodeEditor::draw(std::vector<float>& v, int w, int h, float fs, float dt) {
  const float cw = 8.f * fs, ch = 12.f * fs, pad = 4.f * fs, gap = 3.f * fs;
  const float BG[4] = {0.05f, 0.06f, 0.08f, 1}, BAR[4] = {0.12f, 0.13f, 0.17f, 1}, KEY[4] = {0.24f, 0.25f, 0.30f, 1};
  const float SPEC[4] = {0.17f, 0.18f, 0.22f, 1}, ON[4] = {0.17f, 0.5f, 0.97f, 1}, WHITE[4] = {1, 1, 1, 1};
  const float DIM[4] = {0.5f, 0.52f, 0.58f, 1}, RUNC[4] = {0.15f, 0.6f, 0.3f, 1};
  const float COL[6][4] = {{0.92f, 0.93f, 0.95f, 1}, {0.45f, 0.7f, 1.f, 1}, {1.f, 0.8f, 0.4f, 1},
                           {0.5f, 0.75f, 0.5f, 1}, {1.f, 0.6f, 0.4f, 1}, {0.5f, 0.9f, 0.9f, 1}};
  keys.clear();
  blink += dt;

  // held keys repeat (backspace, arrows, space)
  if (heldId >= 0) {
    heldTime += dt;
    if (heldTime > 0.4f) {
      repeatTime += dt;
      while (repeatTime > 0.05f) { repeatTime -= 0.05f; press(heldKey); }
    }
  }

  efs = std::max(2.f, fs - 1.f);
  charW = 8.f * efs; lineH = 12.f * efs + 2 * efs;
  const float barH = ch + 2 * pad, kh = ch * 2.0f, sh = ch + pad;

  auto addKey = [&](float x, float y, float kw, float khh, int type, char c, const std::string& label,
                    const float* col, const std::string& txt = "", int idx = 0) {
    CKey k; k.x = x; k.y = y; k.w = kw; k.h = khh; k.type = type; k.c = c; k.text = txt; k.label = label; k.idx = idx;
    k.col[0] = col[0]; k.col[1] = col[1]; k.col[2] = col[2]; k.col[3] = col[3];
    keys.push_back(k);
  };

  // ---- bottom: snippet buttons + keyboard (letters or symbols) ----
  struct Sn { const char* label; const char* text; };
  static const Sn SN[] = {{"Call", "Call "}, {"CallFunction", "CallFunction "}, {"GameGetFunction", "GameGetFunction:"},
                          {"If", "If "}, {"Then", " Then"}, {"End", "End"}, {"Print", "Print("}, {"Find", "World:GameFindChild("},
                          {"(", "("}, {")", ")"}, {"[", "["}, {"]", "]"}, {"\"", "\""}, {":", ":"}, {"=", "="}, {".", "."}, {"..", ".."}};
  int snRows = 1;
  {
    float x = pad;
    for (const Sn& s : SN) {
      float bw = (strlen(s.label) + 2) * cw;
      if (x + bw > w - pad) { snRows++; x = pad; }
      x += bw + gap;
    }
  }
  const float kbH = snRows * (sh + gap) + (phoneKb ? 0.f : 4 * (kh + gap));   // phone keyboard: only the shortcut row is ours
  const float kbTop = h - pad - kbH;
  const bool statusLine = !status.empty();
  const float stH = statusLine ? ch + pad : 0;

  const float T = topInset;   // the phone's status bar
  tx = pad; ty = barH + 2 * pad + T; tw = w - 2 * pad;
  th = std::max(2 * lineH, kbTop - gap - stH - ty);
  gutter = 4 * charW;

  if (!showFiles) {
    float x = pad, y = kbTop;
    for (const Sn& s : SN) {
      float bw = (strlen(s.label) + 2) * cw;
      if (x + bw > w - pad) { x = pad; y += sh + gap; }
      addKey(x, y, bw, sh, K_SNIP, 0, s.label, SPEC, s.text);
      x += bw + gap;
    }
    float ky = kbTop + snRows * (sh + gap);
    struct KI { const char* label; int type; char c; float u; };
    std::vector<std::vector<KI>> rows;
    if (!symbols) {
      const char* r1 = "qwertyuiop"; const char* r2 = "asdfghjkl_";
      std::vector<KI> a, b, c, d;
      for (const char* p = r1; *p; p++) a.push_back({nullptr, K_CHAR, *p, 1});
      for (const char* p = r2; *p; p++) b.push_back({nullptr, K_CHAR, *p, 1});
      c.push_back({"SHIFT", K_SHIFT, 0, 1.5f});
      for (const char* p = "zxcvbnm"; *p; p++) c.push_back({nullptr, K_CHAR, *p, 1});
      c.push_back({".", K_CHAR, '.', 1.5f});
      d = {{"?123", K_SYM, 0, 1.5f}, {"<", K_LEFT, 0, 1}, {"", K_CHAR, ' ', 3}, {">", K_RIGHT, 0, 1}, {"DEL", K_BACK, 0, 1.5f}, {"ENTER", K_ENTER, 0, 2}};
      rows = {a, b, c, d};
    } else {
      std::vector<KI> a, b, c, d;
      for (const char* p = "1234567890"; *p; p++) a.push_back({nullptr, K_CHAR, *p, 1});
      for (const char* p = "()[]\":=+-*"; *p; p++) b.push_back({nullptr, K_CHAR, *p, 1});
      for (const char* p = "/%<>~!#,.'"; *p; p++) c.push_back({nullptr, K_CHAR, *p, 1});
      d = {{"ABC", K_SYM, 0, 1.5f}, {"<", K_LEFT, 0, 1}, {"", K_CHAR, ' ', 3}, {">", K_RIGHT, 0, 1}, {"DEL", K_BACK, 0, 1.5f}, {"ENTER", K_ENTER, 0, 2}};
      rows = {a, b, c, d};
    }
    const float u = (w - 2 * pad) / 10.f;
    for (size_t r = 0; r < rows.size() && !phoneKb; r++) {
      float x2 = pad;
      for (const KI& k : rows[r]) {
        std::string lb = k.label ? k.label : std::string(1, k.c);
        if (!k.label && !symbols && shift && isalpha((unsigned char)k.c)) lb[0] = (char)toupper((unsigned char)k.c);
        if (k.type == K_CHAR && k.c == ' ') lb = "";
        bool special = k.type != K_CHAR || k.c == ' ';
        const float* col = (k.type == K_SHIFT && shift) ? ON : (special ? SPEC : KEY);
        addKey(x2, ky + r * (kh + gap), k.u * u, kh, k.type, k.c, lb, col);
        x2 += k.u * u;
      }
    }
  }

  // ---- keep the cursor in view ----
  const int cols = std::max(8, (int)((tw - gutter) / charW));
  if (follow) {
    float cy = cl * lineH;
    if (cy < scrollY) scrollY = cy;
    if (cy + lineH > scrollY + th) scrollY = cy + lineH - th;
    if (cc < colOff) colOff = cc;
    if (cc > colOff + cols - 2) colOff = cc - cols + 2;
  }
  const float maxScroll = std::max(0.f, lines.size() * lineH - th + lineH);
  scrollY = std::min(maxScroll, std::max(0.f, scrollY));
  colOff = std::max(0, colOff);

  // ---- text area ----
  uiRect(v, 0, 0, (float)w, (float)h, BG);
  if (!showFiles) {
    int first = std::max(0, (int)floorf(scrollY / lineH)), last = std::min((int)lines.size() - 1, first + (int)(th / lineH) + 2);
    std::vector<unsigned char> cls;
    for (int li = first; li <= last; li++) {
      float y = ty + li * lineH - scrollY;
      if (li == errLine) { const float E[4] = {0.55f, 0.1f, 0.1f, 0.7f}; uiRect(v, tx, y, tw, lineH, E); }
      if (li == cl) { const float CL[4] = {1, 1, 1, 0.05f}; uiRect(v, tx, y, tw, lineH, CL); }
      char num[16];
      snprintf(num, sizeof num, "%3d", li + 1);
      uiText(v, tx, y + efs, num, efs, DIM);
      const std::string& s = lines[li];
      highlight(s, cls);
      int from = std::min((int)s.size(), colOff), to = std::min((int)s.size(), colOff + cols);
      for (int i = from; i < to;) {          // draw runs of one color
        int j = i;
        while (j < to && cls[j] == cls[i]) j++;
        uiText(v, tx + gutter + (i - colOff) * charW, y + efs, s.substr(i, j - i).c_str(), efs, COL[cls[i]]);
        i = j;
      }
      if (li == cl && fmodf(blink, 1.0f) < 0.6f) {
        float cx = tx + gutter + (cc - colOff) * charW;
        uiRect(v, cx, y, std::max(2.f, (float)efs), lineH, WHITE);
      }
    }
  }
  // cover anything that scrolled past the edges of the text area
  uiRect(v, 0, 0, (float)w, ty, BG);
  uiRect(v, 0, ty + th, (float)w, h - (ty + th), BG);

  // ---- top bar ----
  uiRect(v, 0, 0, (float)w, barH + pad + T, BAR);
  float rx = w - pad;
  auto barBtn = [&](const char* label, int type, const float* col) {
    float bw = (strlen(label) + 2) * cw;
    rx -= bw;
    addKey(rx, pad + T, bw, barH - pad, type, 0, label, col);
    rx -= gap;
  };
  barBtn("X", K_CLOSE, SPEC);
  barBtn("RUN", K_RUN, RUNC);
  barBtn("SAVE", K_SAVE, dirty ? ON : SPEC);
  barBtn("KB", K_KB, phoneKb ? ON : SPEC);                 // blue = your phone's own keyboard
  float fw = 7 * cw, plw = 3 * cw;
  addKey(pad, pad + T, fw, barH - pad, K_FILES, 0, "FILES", showFiles ? ON : SPEC);
  addKey(pad + fw + gap, pad + T, plw, barH - pad, K_ADD, 0, "+", showAdd ? ON : RUNC);   // insert a new script
  {
    std::string head;
    for (size_t i = 0; i < lines.size() && i < 12; i++) head += lines[i] + "\n";
    std::string nm = "[" + kindOfText(head) + "] " + fileName + (dirty ? " *" : "");
    float nx = pad + fw + gap + plw + gap + pad;
    int maxc = std::max(4, (int)((rx - nx) / cw));
    if ((int)nm.size() > maxc) nm = nm.substr(0, maxc);
    uiText(v, nx, pad + T + (barH - pad - ch) / 2, nm.c_str(), fs, WHITE);
  }

  if (statusLine) {
    const float S2[4] = {0.1f, 0.11f, 0.14f, 1};
    uiRect(v, 0, kbTop - gap - stH, (float)w, stH, S2);
    std::string st2 = status;
    int maxc = std::max(8, (int)((w - 2 * pad) / cw));
    if ((int)st2.size() > maxc) st2 = st2.substr(0, maxc);
    const float* sc = errLine >= 0 || status.compare(0, 4, "LINE") == 0 ? COL[2] : COL[3];
    uiText(v, pad, kbTop - gap - stH + pad / 2, st2.c_str(), fs, sc);
  }

  // ---- file list ----
  if (showFiles) {
    const float rowH = kh, listY = ty;
    float y = listY;
    uiText(v, pad, y, "YOUR SCRIPTS (built-in ones can be edited too)", fs, DIM);
    y += ch + gap;
    for (size_t i = 0; i < fileNames.size() && y + rowH <= h - pad; i++) {
      bool user = fileUser[i] != 0;
      bool isBuiltIn = true;   // true when an asset with this name exists (the user copy overrides it)
      std::string label = fileNames[i];
      float delW = user ? 8 * cw : 0;
      CKey open; open.x = pad; open.y = y; open.w = w - 2 * pad - (delW > 0 ? delW + gap : 0); open.h = rowH;
      open.type = K_OPEN; open.idx = (int)i; open.c = 0;
      open.label = "[" + (i < fileKind.size() ? fileKind[i] : std::string("SCRIPT")) + "] " + label + (user ? "  (yours)" : "");
      const float* col = fileNames[i] == fileName ? ON : KEY;
      open.col[0] = col[0]; open.col[1] = col[1]; open.col[2] = col[2]; open.col[3] = col[3];
      keys.push_back(open);
      if (user) {
        CKey del; del.x = w - pad - delW; del.y = y; del.w = delW; del.h = rowH; del.type = K_DEL; del.idx = (int)i;
        del.c = 0; del.label = "DELETE";
        const float R[4] = {0.55f, 0.15f, 0.15f, 1};
        del.col[0] = R[0]; del.col[1] = R[1]; del.col[2] = R[2]; del.col[3] = R[3];
        keys.push_back(del);
      }
      (void)isBuiltIn;
      y += rowH + gap;
    }
  }

  // ---- the "+" menu: insert a script object ----
  if (showAdd) {
    const float mx = pad + fw + gap, mw = (strlen("+ ControlTablescript") + 2) * cw, mh = kh * 0.9f;
    float my = barH + pad + T;
    const float items[3] = {K_ADD_SERVER, K_ADD_CLIENT, K_ADD_TABLE};
    const char* names[3] = {"+ ServerScript", "+ ClientScript", "+ ControlTablescript"};
    for (int i = 0; i < 3; i++) {
      addKey(mx, my, std::min(mw, (float)w - mx - pad), mh, (int)items[i], 0, names[i], RUNC);
      my += mh + gap;
    }
  }

  // ---- draw all keys ----
  for (const CKey& k : keys) {
    uiRect(v, k.x + gap / 2, k.y + gap / 2, k.w - gap, k.h - gap, k.col);
    if (!k.label.empty()) {
      float lw = k.label.size() * cw;
      float lx = (k.type == K_OPEN) ? k.x + cw : k.x + (k.w - lw) / 2;
      uiText(v, lx, k.y + (k.h - ch) / 2, k.label.c_str(), fs, WHITE);
    }
  }
}
