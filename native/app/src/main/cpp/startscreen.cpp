// Roblox Studio-style start screen: create, open, rename, and delete experiences.
#include "engine.h"
#include "uidraw.h"
#include <algorithm>
#include <cmath>
#include <cstring>

enum {
  SA_NEW = 1, SA_OPEN, SA_RENAME, SA_DELETE,
  SA_TMPL0, SA_TMPL1, SA_TMPL2,
  SA_INPUT, SA_OK, SA_CANCEL
};

static std::vector<std::string> wrapWords(const std::string& text, int maxc) {
  std::vector<std::string> lines;
  std::string cur;
  for (char c : text) {
    if (c == '\n') { lines.push_back(cur); cur.clear(); continue; }
    cur += c;
    if ((int)cur.size() >= maxc) {
      size_t sp = cur.rfind(' ');
      if (sp != std::string::npos && sp > 0) {
        std::string rest = cur.substr(sp + 1);
        cur = cur.substr(0, sp);
        lines.push_back(cur);
        cur = rest;
      } else {
        lines.push_back(cur);
        cur.clear();
      }
    }
  }
  if (!cur.empty() || lines.empty()) lines.push_back(cur);
  return lines;
}

static const float* templateColor(const std::string& t) {
  if (t == "Obby") return uc::axY;
  if (t == "Baseplate") return uc::axZ;
  if (t == "Imported") return uc::warn;
  return uc::dim;
}

void StartScreen::refresh() {
  items = listExperiences(rootDir);
  if (!activeId.empty()) {
    bool found = false;
    for (const ExpInfo& e : items) if (e.id == activeId) found = true;
    if (!found) activeId.clear();
  }
}

void StartScreen::openNew() {
  dialog = DLG_NEW;
  dlgIdx = -1;
  tmpl = 1;  // Baseplate default
  nameInput.clear();
  status.clear();
  statusErr = false;
  kbReq = 1;
}

void StartScreen::openRename(int idx) {
  if (idx < 0 || idx >= (int)items.size()) return;
  dialog = DLG_RENAME;
  dlgIdx = idx;
  nameInput = items[idx].name;
  status.clear();
  statusErr = false;
  kbReq = 1;
}

void StartScreen::openDelete(int idx) {
  if (idx < 0 || idx >= (int)items.size()) return;
  dialog = DLG_DELETE;
  dlgIdx = idx;
  status.clear();
  statusErr = false;
  kbReq = 2;
}

void StartScreen::closeDialog() {
  dialog = DLG_NONE;
  dlgIdx = -1;
  status.clear();
  statusErr = false;
  kbReq = 2;
}

void StartScreen::confirmDialog() {
  if (dialog == DLG_NEW) {
    std::string id, err;
    if (!createExperience(rootDir, nameInput, tmpl, id, err)) {
      status = err;
      statusErr = true;
      return;
    }
    refresh();
    closeDialog();
    openId = id;
    cmd = ST_OPEN;
  } else if (dialog == DLG_RENAME) {
    if (dlgIdx < 0 || dlgIdx >= (int)items.size()) { closeDialog(); return; }
    std::string err;
    if (!renameExperience(rootDir, items[dlgIdx].id, nameInput, err)) {
      status = err;
      statusErr = true;
      return;
    }
    refresh();
    closeDialog();
    status = "Renamed experience";
    statusErr = false;
  } else if (dialog == DLG_DELETE) {
    if (dlgIdx < 0 || dlgIdx >= (int)items.size()) { closeDialog(); return; }
    std::string id = items[dlgIdx].id;
    std::string nm = items[dlgIdx].name;
    bool ok = deleteExperience(rootDir, id);
    if (ok && id == activeId) activeId.clear();
    refresh();
    closeDialog();
    status = ok ? ("Deleted " + nm) : "Could not delete experience";
    statusErr = !ok;
  }
}

void StartScreen::typedText(const std::string& s) {
  if (dialog != DLG_NEW && dialog != DLG_RENAME) return;
  for (size_t i = 0; i < s.size(); i++) {
    unsigned char c = (unsigned char)s[i];
    if (c == '\b') backspace();
    else if (c == '\n') { confirmDialog(); return; }
    else if (c == '\r') continue;
    else if (c >= 32 && c < 127) {
      if (nameInput.size() < 40) { nameInput += (char)c; status.clear(); statusErr = false; }
    } else if (c == 0xE2 && i + 2 < s.size()) {  // smart quotes / dashes
      unsigned char a = (unsigned char)s[i + 1], b = (unsigned char)s[i + 2];
      if (nameInput.size() < 40) {
        if (a == 0x80 && (b == 0x9C || b == 0x9D)) nameInput += '"';
        else if (a == 0x80 && (b == 0x98 || b == 0x99)) nameInput += '\'';
        else if (a == 0x80 && (b == 0x93 || b == 0x94)) nameInput += '-';
      }
      i += 2;
    } else if (c >= 0xC0) {
      i += (c >= 0xF0 ? 3 : (c >= 0xE0 ? 2 : 1));
    }
  }
}

void StartScreen::backspace() {
  if ((dialog == DLG_NEW || dialog == DLG_RENAME) && !nameInput.empty()) {
    nameInput.pop_back();
    status.clear();
    statusErr = false;
  }
}

void StartScreen::back() {
  if (dialog != DLG_NONE) { closeDialog(); return; }
  if (!activeId.empty()) {
    openId = activeId;
    cmd = ST_OPEN;
  }
}

void StartScreen::down(int id, float x, float y) {
  for (size_t i = keys.size(); i-- > 0;) {
    const StartKey& k = keys[i];
    if (!k.enabled) continue;
    if (x >= k.x && x <= k.x + k.w && y >= k.y && y <= k.y + k.h) {
      switch (k.action) {
        case SA_NEW: openNew(); break;
        case SA_OPEN:
          if (k.idx >= 0 && k.idx < (int)items.size()) {
            openId = items[k.idx].id;
            cmd = ST_OPEN;
          }
          break;
        case SA_RENAME: openRename(k.idx); break;
        case SA_DELETE: openDelete(k.idx); break;
        case SA_TMPL0: tmpl = 0; break;
        case SA_TMPL1: tmpl = 1; break;
        case SA_TMPL2: tmpl = 2; break;
        case SA_INPUT: kbReq = 1; break;
        case SA_OK: confirmDialog(); break;
        case SA_CANCEL: closeDialog(); break;
        default: break;
      }
      return;
    }
  }
  if (dialog == DLG_NONE && scrollId < 0 && listR.has(x, y)) {
    scrollId = id;
    downY = y;
    scrollStart = scrollY;
    moved = false;
  }
}

void StartScreen::move(int id, float x, float y) {
  (void)x;
  if (id != scrollId) return;
  if (fabsf(y - downY) > 12.f) moved = true;
  if (moved) scrollY = scrollStart - (y - downY);
}

void StartScreen::up(int id) {
  if (id != scrollId) return;
  scrollId = -1;
}

void StartScreen::draw(std::vector<float>& v, int w, int h, float fs, float dt) {
  const float cw = 8.f * fs, ch = 12.f * fs, pad = 4.f * fs, gap = 3.f * fs;
  const float sx = inset[0], sy = inset[1];
  const float sw = std::max(1.f, (float)w - inset[0] - inset[2]);
  const float sh = std::max(1.f, (float)h - inset[1] - inset[3]);
  const float GREEN[4] = {0.15f, 0.60f, 0.30f, 1};
  const float RED[4] = {0.62f, 0.18f, 0.18f, 1};
  const float DIMBG[4] = {0, 0, 0, 0.62f};
  const float CARD[4] = {0.20f, 0.20f, 0.21f, 1};

  keys.clear();
  blink += dt;

  auto addBtn = [&](float x, float y, float bw, float bh, int action, int idx, const char* label, const float* col) {
    StartKey k;
    k.x = x; k.y = y; k.w = bw; k.h = bh; k.action = action; k.idx = idx; k.label = label;
    for (int i = 0; i < 4; i++) k.col[i] = col[i];
    if (dialog == DLG_NONE || action >= SA_TMPL0) keys.push_back(k);
    dRect(v, x, y, bw, bh, col);
    dRect(v, x, y + bh - 2, bw, 2, uc::line);
    dText(v, x + (bw - dTW(label, fs)) / 2, y + (bh - ch) / 2, label, fs, uc::white);
  };

  // Full background
  dRect(v, 0, 0, (float)w, (float)h, uc::bg);

  // Header bar
  const float bh = ch + 2 * pad;
  const float hdrH = bh + 2 * pad;
  dRect(v, sx, sy, sw, hdrH, uc::header);
  dRect(v, sx, sy + hdrH - 2, sw, 2, uc::line);
  const char* fullNew = "+ New Experience";
  const char* shortNew = "+ New";
  const float fullNewW = dTW(fullNew, fs) + 2 * pad;
  const char* newLabel = (sw > fullNewW + dTW("Minity", fs) + 6 * pad) ? fullNew : shortNew;
  const float newW = dTW(newLabel, fs) + 2 * pad;
  const char* title = (sw > newW + dTW("Minity - Experiences", fs) + 5 * pad) ? "Minity - Experiences" : "Minity";

  // Footer status bar
  const float footH = !status.empty() ? (ch + pad * 1.5f) : 0.f;
  const float secY = sy + hdrH + pad;
  listR = {sx + pad, secY + ch + pad, std::max(1.f, sw - 2 * pad),
           std::max(1.f, (sy + sh - footH - pad) - (secY + ch + pad))};

  dText(v, sx + pad, secY, "My Experiences", fs, uc::dim);

  // Experience rows (single-line card on wide screens, 2-row card on narrow portrait screens)
  const float openW = dTW("Open", fs) + 2 * pad;
  const float renW = dTW("Rename", fs) + 2 * pad;
  const float delW = dTW("Delete", fs) + 2 * pad;
  const float btnsW = openW + renW + delW + 2 * gap;
  const bool wide = listR.w >= btnsW + 18 * cw;
  const float cardH = wide ? (bh + 2 * pad) : (2 * ch + pad + bh + 2 * pad);
  const float contentH = items.empty() ? 0.f : items.size() * (cardH + gap);
  const float maxScroll = std::max(0.f, contentH - listR.h);
  scrollY = std::min(maxScroll, std::max(0.f, scrollY));

  if (items.empty()) {
    std::vector<std::string> msg = wrapWords("No experiences yet. Tap + New Experience to start.",
                                             std::max(12, (int)(listR.w / cw)));
    float my = listR.y + pad * 2;
    for (const std::string& l : msg) {
      dText(v, listR.x + (listR.w - dTW(l.c_str(), fs)) / 2, my, l.c_str(), fs, uc::dim);
      my += ch + gap;
    }
  } else {
    float y = listR.y - scrollY;
    for (size_t i = 0; i < items.size(); i++) {
      const ExpInfo& e = items[i];
      if (y + cardH >= listR.y && y <= listR.y + listR.h) {
        dRect(v, listR.x, y, listR.w, cardH, (i % 2) ? uc::alt : CARD);
        dOutline(v, listR.x, y, listR.w, cardH, 2, e.id == activeId ? uc::sel : uc::line);
        dRect(v, listR.x, y, std::max(6.f, pad * 0.8f), cardH, templateColor(e.templ));

        const float tx = listR.x + pad * 1.8f;
        const std::string sub = e.templ + (e.id == activeId ? "  (open)" : "");
        if (wide) {
          const float bx = listR.x + listR.w - pad - btnsW;
          const float by = y + (cardH - bh) / 2;
          const float availW = std::max(4 * cw, bx - gap - tx);
          dTextClip(v, tx, y + pad * 0.8f, e.name.c_str(), fs, uc::white, availW);
          dTextClip(v, tx, y + pad * 0.8f + ch + gap * 0.5f, sub.c_str(), fs, uc::dim, availW);
          if (by >= listR.y && by + bh <= listR.y + listR.h) {
            addBtn(bx, by, openW, bh, SA_OPEN, (int)i, "Open", e.id == activeId ? uc::play : uc::sel);
            addBtn(bx + openW + gap, by, renW, bh, SA_RENAME, (int)i, "Rename", uc::btn);
            addBtn(bx + openW + renW + 2 * gap, by, delW, bh, SA_DELETE, (int)i, "Delete", RED);
          }
        } else {
          const float availW = std::max(4 * cw, listR.w - pad * 2.8f);
          dTextClip(v, tx, y + pad, e.name.c_str(), fs, uc::white, availW);
          dTextClip(v, tx, y + pad + ch + gap * 0.5f, sub.c_str(), fs, uc::dim, availW);
          const float by = y + pad + 2 * ch + pad;
          const float bw = (listR.w - pad * 2.8f - 2 * gap) / 3.f;
          if (by >= listR.y && by + bh <= listR.y + listR.h) {
            addBtn(tx, by, bw, bh, SA_OPEN, (int)i, "Open", e.id == activeId ? uc::play : uc::sel);
            addBtn(tx + bw + gap, by, bw, bh, SA_RENAME, (int)i, "Rename", uc::btn);
            addBtn(tx + 2 * (bw + gap), by, bw, bh, SA_DELETE, (int)i, "Delete", RED);
          }
        }
      }
      y += cardH + gap;
    }
  }

  // Cover anything scrolled above/below list area
  dRect(v, sx, sy, sw, listR.y - sy, uc::bg);
  dRect(v, sx, listR.y + listR.h, sw, (sy + sh) - (listR.y + listR.h), uc::bg);
  // Redraw header bar & register + New button last so scrolled items can't intercept touches.
  dRect(v, sx, sy, sw, hdrH, uc::header);
  dRect(v, sx, sy + hdrH - 2, sw, 2, uc::line);
  addBtn(sx + sw - pad - newW, sy + pad, newW, bh, SA_NEW, -1, newLabel, GREEN);
  dText(v, sx + pad, sy + (hdrH - ch) / 2, title, fs, uc::white);
  dText(v, sx + pad, secY, "My Experiences", fs, uc::dim);

  if (footH > 0.f && dialog == DLG_NONE) {
    const float fy = sy + sh - footH;
    dRect(v, sx, fy, sw, footH, uc::header);
    dRect(v, sx, fy, sw, 2, uc::line);
    dTextClip(v, sx + pad, fy + (footH - ch) / 2, status.c_str(), fs, statusErr ? uc::err : uc::text, sw - 2 * pad);
  }

  // Modal dialogs
  if (dialog == DLG_NONE) return;
  dRect(v, 0, 0, (float)w, (float)h, DIMBG);

  const float mw = std::min(sw - 2 * pad, std::max(28 * cw, 0.7f * sw));
  const float iw = mw - 2 * pad;
  const float errH = (!status.empty() && statusErr) ? (ch + gap) : 0.f;

  if (dialog == DLG_NEW || dialog == DLG_RENAME) {
    const bool isNew = (dialog == DLG_NEW);
    const float mh = pad + ch + gap + (ch + gap + bh + gap) +
                     (isNew ? (ch + gap + bh + gap) : 0.f) + errH + bh + pad;
    const float mx = sx + (sw - mw) / 2;
    const float my = sy + std::max(pad, std::min(sh * 0.08f, (sh - mh) * 0.25f));
    dRect(v, mx, my, mw, mh, uc::panel);
    dOutline(v, mx, my, mw, mh, 2, uc::line);

    float cy = my + pad;
    dText(v, mx + pad, cy, isNew ? "New Experience" : "Rename Experience", fs, uc::white);
    cy += ch + gap;

    dText(v, mx + pad, cy, "Name", fs, uc::dim);
    cy += ch + gap;

    // Input box
    Rc inp{mx + pad, cy, iw, bh};
    StartKey ik;
    ik.x = inp.x; ik.y = inp.y; ik.w = inp.w; ik.h = inp.h; ik.action = SA_INPUT;
    keys.push_back(ik);
    dRect(v, inp.x, inp.y, inp.w, inp.h, uc::field);
    dOutline(v, inp.x, inp.y, inp.w, inp.h, 2, uc::sel);
    std::string shown = nameInput;
    const int maxc = std::max(4, (int)((inp.w - 2 * pad - cw) / cw));
    if ((int)shown.size() > maxc) shown = shown.substr(shown.size() - maxc);
    const float ty = inp.y + (inp.h - ch) / 2;
    if (!shown.empty()) dText(v, inp.x + pad, ty, shown.c_str(), fs, uc::white);
    else dText(v, inp.x + pad, ty, "Experience name...", fs, uc::dim);
    if (fmodf(blink, 1.0f) < 0.6f) {
      float cx = inp.x + pad + dTW(shown.c_str(), fs);
      dRect(v, cx, inp.y + pad * 0.7f, std::max(2.f, fs), inp.h - pad * 1.4f, uc::white);
    }
    cy += bh + gap;

    if (isNew) {
      dText(v, mx + pad, cy, "Template", fs, uc::dim);
      cy += ch + gap;
      static const char* TN[3] = {"Empty", "Baseplate", "Obby"};
      const float tw = (iw - 2 * gap) / 3.f;
      for (int i = 0; i < 3; i++) {
        addBtn(mx + pad + i * (tw + gap), cy, tw, bh, SA_TMPL0 + i, -1, TN[i], tmpl == i ? uc::play : uc::btn);
      }
      cy += bh + gap;
    }

    if (errH > 0.f) {
      dTextClip(v, mx + pad, cy, status.c_str(), fs, uc::err, iw);
      cy += errH;
    }

    const float bw = (iw - gap) / 2.f;
    addBtn(mx + pad, cy, bw, bh, SA_CANCEL, -1, "Cancel", uc::btn);
    addBtn(mx + pad + bw + gap, cy, bw, bh, SA_OK, -1, isNew ? "Create" : "Save", isNew ? GREEN : uc::play);
  } else if (dialog == DLG_DELETE) {
    const std::string nm = (dlgIdx >= 0 && dlgIdx < (int)items.size()) ? items[dlgIdx].name : "";
    std::string body = "Delete \"" + nm + "\" and all of its scenes, scripts, and settings? This cannot be undone.";
    std::vector<std::string> lines = wrapWords(body, std::max(14, (int)(iw / cw)));
    const float mh = pad + ch + gap + lines.size() * (ch + gap) + bh + pad;
    const float mx = sx + (sw - mw) / 2;
    const float my = sy + (sh - mh) / 2;
    dRect(v, mx, my, mw, mh, uc::panel);
    dOutline(v, mx, my, mw, mh, 2, uc::line);

    float cy = my + pad;
    dText(v, mx + pad, cy, "Delete Experience?", fs, uc::white);
    cy += ch + gap;
    for (const std::string& l : lines) {
      dText(v, mx + pad, cy, l.c_str(), fs, uc::text);
      cy += ch + gap;
    }
    const float bw = (iw - gap) / 2.f;
    addBtn(mx + pad, cy, bw, bh, SA_CANCEL, -1, "Cancel", uc::btn);
    addBtn(mx + pad + bw + gap, cy, bw, bh, SA_OK, -1, "Delete", RED);
  }
}
