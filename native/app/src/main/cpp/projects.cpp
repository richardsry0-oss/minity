// Per-experience storage, one-time migration of the legacy single project, and starter templates.
#include "engine.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <dirent.h>
#include <initializer_list>
#include <sys/stat.h>
#include <unistd.h>

static bool mkdirIfNeeded(const std::string& path) {
  if (path.empty()) return false;
  struct stat st;
  if (stat(path.c_str(), &st) == 0) return S_ISDIR(st.st_mode);
  return mkdir(path.c_str(), 0755) == 0;
}

static bool fileExists(const std::string& path) {
  struct stat st;
  return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

static bool copyFile(const std::string& src, const std::string& dst) {
  FILE* in = fopen(src.c_str(), "rb");
  if (!in) return false;
  FILE* out = fopen(dst.c_str(), "wb");
  if (!out) { fclose(in); return false; }
  char buf[4096];
  size_t n;
  bool ok = true;
  while ((n = fread(buf, 1, sizeof buf, in)) > 0) {
    if (fwrite(buf, 1, n, out) != n) { ok = false; break; }
  }
  if (ferror(in)) ok = false;
  fclose(in);
  if (fclose(out) != 0) ok = false;
  return ok;
}

static bool writeText(const std::string& path, const std::string& text) {
  FILE* f = fopen(path.c_str(), "wb");
  if (!f) return false;
  size_t n = fwrite(text.data(), 1, text.size(), f);
  fclose(f);
  return n == text.size();
}

static bool readText(const std::string& path, std::string& out) {
  FILE* f = fopen(path.c_str(), "rb");
  if (!f) return false;
  char buf[2048];
  size_t n;
  out.clear();
  while ((n = fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
  fclose(f);
  return true;
}

static bool endsZyo(const std::string& s) {
  return s.size() > 4 && s.compare(s.size() - 4, 4, ".zyo") == 0;
}

static std::string cleanName(const std::string& raw) {
  std::string s;
  for (char c : raw) {
    if (c == '\r' || c == '\n' || c == '\t') s += ' ';
    else if ((unsigned char)c >= 32 && (unsigned char)c < 127) s += c;
  }
  size_t a = s.find_first_not_of(' ');
  if (a == std::string::npos) return "";
  size_t b = s.find_last_not_of(' ');
  s = s.substr(a, b - a + 1);
  if (s.size() > 40) s.resize(40);
  return s;
}

static std::string makeSlug(const std::string& name) {
  std::string out;
  for (char c : name) {
    if (isalnum((unsigned char)c)) out += (char)tolower((unsigned char)c);
    else if ((c == ' ' || c == '-' || c == '_') && !out.empty() && out.back() != '_') out += '_';
    if (out.size() >= 24) break;
  }
  while (!out.empty() && out.back() == '_') out.pop_back();
  return out.empty() ? "exp" : out;
}

static bool validId(const std::string& id) {
  if (id.empty() || id[0] == '.' || id.find('/') != std::string::npos || id.find('\\') != std::string::npos) return false;
  return true;
}

static std::string uniqueId(const std::string& baseDir, const std::string& desired) {
  std::string base = makeSlug(desired);
  struct stat st;
  if (stat((baseDir + "/" + base).c_str(), &st) != 0) return base;
  for (int i = 2;; i++) {
    std::string cand = base + "_" + std::to_string(i);
    if (stat((baseDir + "/" + cand).c_str(), &st) != 0) return cand;
  }
}

static bool readMeta(const std::string& dir, const std::string& id, ExpInfo& out) {
  std::string txt;
  if (!readText(dir + "/meta.txt", txt)) return false;
  out = ExpInfo();
  out.id = id;
  out.name = id;
  out.templ = "Empty";
  size_t pos = 0;
  while (pos < txt.size()) {
    size_t nl = txt.find('\n', pos);
    if (nl == std::string::npos) nl = txt.size();
    std::string line = txt.substr(pos, nl - pos);
    pos = nl + 1;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.compare(0, 5, "name=") == 0) out.name = line.substr(5);
    else if (line.compare(0, 9, "template=") == 0) out.templ = line.substr(9);
    else if (line.compare(0, 8, "updated=") == 0) out.updated = atoll(line.c_str() + 8);
  }
  return true;
}

static bool writeMeta(const std::string& dir, const ExpInfo& info) {
  std::string txt = "name=" + cleanName(info.name) + "\ntemplate=" + info.templ +
                    "\nupdated=" + std::to_string(info.updated) + "\n";
  return writeText(dir + "/meta.txt", txt);
}

static bool removeTree(const std::string& path) {
  struct stat st;
  if (lstat(path.c_str(), &st) != 0) return false;
  if (!S_ISDIR(st.st_mode)) return unlink(path.c_str()) == 0;
  DIR* d = opendir(path.c_str());
  if (!d) return false;
  std::vector<std::string> entries;
  while (dirent* e = readdir(d)) {
    std::string nm = e->d_name;
    if (nm == "." || nm == "..") continue;
    entries.push_back(path + "/" + nm);
  }
  closedir(d);
  bool ok = true;
  for (const std::string& child : entries) {
    if (!removeTree(child)) ok = false;
  }
  return rmdir(path.c_str()) == 0 && ok;
}

static Obj makeObj(const char* name, const char* type, float x, float y, float z,
                   float sx, float sy, float sz, const char* hexCol) {
  Obj o;
  o.name = name;
  o.type = type;
  o.pos[0] = x; o.pos[1] = y; o.pos[2] = z;
  o.scl[0] = sx; o.scl[1] = sy; o.scl[2] = sz;
  parseColor(hexCol, o.col);
  return o;
}

static void addRule(Scene& sc, const char* ev, const char* target, const char* action,
                    std::initializer_list<const char*> args) {
  Rule r;
  r.event = ev; r.target = target; r.action = action;
  for (const char* a : args) r.args.push_back(a);
  sc.rules.push_back(r);
}

static void buildTemplateScene(int tmpl, Scene& sc) {
  sc = Scene();
  sc.player = PlayerCfg();
  sc.player.speed = 5.f;
  sc.player.jump = 8.f;
  sc.player.third = true;
  sc.player.camDist = 5.f;
  if (tmpl == 0) {   // Empty
    sc.player.spawn[0] = 0; sc.player.spawn[1] = 0; sc.player.spawn[2] = 6;
    sc.sunElev = 30; sc.sunAz = 160;
    sc.showGround = false;
  } else if (tmpl == 1) {   // Baseplate
    sc.player.spawn[0] = 0; sc.player.spawn[1] = 0.5f; sc.player.spawn[2] = 6;
    sc.sunElev = 30; sc.sunAz = 160;
    sc.objs.push_back(makeObj("Baseplate", "cube", 0, 0, 0, 40, 0.4f, 40, "#6f787e"));
    sc.objs.push_back(makeObj("Spawn", "cube", 0, 0.4f, 6, 4, 0.1f, 4, "#b8c0c8"));
  } else {   // Obby (jumps checked against GRAVITY=20, speed=5, jump=8.5, STEP=0.35)
    sc.player.jump = 8.5f;
    sc.player.spawn[0] = 0; sc.player.spawn[1] = 0.5f; sc.player.spawn[2] = 1;
    sc.sunElev = 35; sc.sunAz = 145;
    sc.objs.push_back(makeObj("Start", "cube", 0, 0, 0, 6, 0.5f, 6, "#7a8288"));
    sc.objs.push_back(makeObj("Step1", "cube", 0, 0.5f, -5.5f, 3, 0.5f, 3, "#3b82f6"));
    sc.objs.push_back(makeObj("Step2", "cube", 0, 1.0f, -10.5f, 3, 0.5f, 3, "#14b8a6"));
    sc.objs.push_back(makeObj("Lava", "cube", 0, 0, -8.0f, 8, 0.2f, 6, "#e61919"));
    sc.objs.push_back(makeObj("Step3", "cube", 0, 1.3f, -15.5f, 3, 0.5f, 3, "#a855f7"));
    sc.objs.push_back(makeObj("JumpPad", "cube", 0, 1.8f, -15.5f, 2, 0.25f, 2, "#1ab333"));
    sc.objs.push_back(makeObj("HighPlat", "cube", 0, 3.0f, -21.0f, 4, 0.5f, 4, "#06b6d4"));
    sc.objs.push_back(makeObj("Mover", "cube", -2, 3.2f, -26.5f, 3, 0.4f, 3, "#ff801a"));
    sc.objs.push_back(makeObj("Finish", "cube", 0, 3.4f, -32.0f, 6, 0.5f, 6, "#ffd926"));
    sc.objs.push_back(makeObj("Coin1", "cube", 0, 2.0f, -10.5f, 0.5f, 0.5f, 0.5f, "#ffd926"));
    sc.objs.push_back(makeObj("Coin2", "cube", 0, 4.0f, -21.0f, 0.5f, 0.5f, 0.5f, "#ffd926"));

    addRule(sc, "touch", "Lava", "respawn", {});
    addRule(sc, "touch", "Lava", "message", {"OUCH!"});
    addRule(sc, "touch", "JumpPad", "bounce", {"13"});
    addRule(sc, "update", "Mover", "patrol", {"4", "0", "0", "3"});
    addRule(sc, "update", "Coin1", "spin", {"180"});
    addRule(sc, "update", "Coin1", "bob", {"0.2", "3"});
    addRule(sc, "touch", "Coin1", "message", {"COIN!"});
    addRule(sc, "touch", "Coin1", "hide", {});
    addRule(sc, "update", "Coin2", "spin", {"180"});
    addRule(sc, "update", "Coin2", "bob", {"0.2", "3"});
    addRule(sc, "touch", "Coin2", "message", {"COIN!"});
    addRule(sc, "touch", "Coin2", "hide", {});
    addRule(sc, "touch", "Finish", "message", {"YOU", "WIN!"});
  }
}

// ---------------------------------------------------------------- public API
std::string expBaseDir(const std::string& rootDir) { return rootDir + "/experiences"; }
std::string expDir(const std::string& rootDir, const std::string& id) { return expBaseDir(rootDir) + "/" + id; }
std::string expLevelPath(const std::string& rootDir, const std::string& id) { return expDir(rootDir, id) + "/level.txt"; }
std::string expSettingsPath(const std::string& rootDir, const std::string& id) { return expDir(rootDir, id) + "/settings.txt"; }
std::string expScriptsDir(const std::string& rootDir, const std::string& id) { return expDir(rootDir, id) + "/scripts"; }
std::string expModelsDir(const std::string& rootDir, const std::string& id) { return expDir(rootDir, id) + "/models"; }

static bool endsGlb(const std::string& s) {
  if (s.size() <= 4) return false;
  std::string ext = s.substr(s.size() - 4);
  for (char& c : ext) c = (char)tolower((unsigned char)c);
  return ext == ".glb";
}

static std::string cleanAssetFile(const std::string& raw) {
  size_t slash = raw.find_last_of("/\\");
  std::string base = (slash == std::string::npos) ? raw : raw.substr(slash + 1);
  std::string out;
  for (char c : base) {
    if (isalnum((unsigned char)c) || c == '.' || c == '_' || c == '-') out += c;
    else out += '_';
  }
  while (!out.empty() && out[0] == '.') out.erase(0, 1);
  return out.empty() ? "asset" : out;
}

std::vector<std::string> listModels(const std::string& modelsDir) {
  std::vector<std::string> out;
  if (modelsDir.empty()) return out;
  DIR* d = opendir(modelsDir.c_str());
  if (!d) return out;
  while (dirent* e = readdir(d)) {
    std::string nm = e->d_name;
    if (endsGlb(nm)) out.push_back(nm);
  }
  closedir(d);
  std::sort(out.begin(), out.end());
  return out;
}

bool importAssetFile(const std::string& srcPath, const std::string& dstDir, const std::string& displayName, std::string& outName) {
  if (!mkdirIfNeeded(dstDir)) return false;
  std::string clean = cleanAssetFile(displayName);
  size_t dot = clean.rfind('.');
  std::string stem = (dot == std::string::npos) ? clean : clean.substr(0, dot);
  std::string ext = (dot == std::string::npos) ? "" : clean.substr(dot);
  for (char& c : ext) c = (char)tolower((unsigned char)c);
  if (stem.empty()) stem = "asset";

  std::string cand = stem + ext;
  for (int i = 2; fileExists(dstDir + "/" + cand); i++) {
    cand = stem + "_" + std::to_string(i) + ext;
  }
  std::string dstPath = dstDir + "/" + cand;
  if (!copyFile(srcPath, dstPath)) {
    unlink(dstPath.c_str());
    return false;
  }
  outName = cand;
  return true;
}

static bool dirExists(const std::string& path) {
  struct stat st;
  return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

static bool backupLegacyFiles(const std::string& rootDir) {
  const std::string backupDir = rootDir + "/legacy_backup";
  struct stat st;
  if (stat(backupDir.c_str(), &st) == 0) return true;  // never overwrite an existing backup

  const std::string legacyLevel = rootDir + "/level.txt";
  const std::string legacySet = rootDir + "/settings.txt";
  const std::string oldScr = rootDir + "/scripts";
  const bool hasLevel = fileExists(legacyLevel);
  const bool hasSet = fileExists(legacySet);
  const bool hasScr = dirExists(oldScr);
  if (!hasLevel && !hasSet && !hasScr) return true;  // nothing legacy on disk to back up

  // Copy into a temp folder first and rename on success so legacy_backup is never half-written.
  const std::string tmpDir = rootDir + "/legacy_backup.tmp";
  if (stat(tmpDir.c_str(), &st) == 0) removeTree(tmpDir);
  if (!mkdirIfNeeded(tmpDir)) return false;

  bool ok = true;
  if (hasLevel && !copyFile(legacyLevel, tmpDir + "/level.txt")) ok = false;
  if (ok && hasSet && !copyFile(legacySet, tmpDir + "/settings.txt")) ok = false;
  if (ok && hasScr) {
    const std::string dstScr = tmpDir + "/scripts";
    if (!mkdirIfNeeded(dstScr)) {
      ok = false;
    } else {
      DIR* d = opendir(oldScr.c_str());
      if (!d) {
        ok = false;
      } else {
        while (ok) {
          dirent* e = readdir(d);
          if (!e) break;
          std::string nm = e->d_name;
          if (nm == "." || nm == "..") continue;
          std::string srcPath = oldScr + "/" + nm;
          struct stat est;
          if (stat(srcPath.c_str(), &est) == 0 && S_ISREG(est.st_mode)) {
            if (!copyFile(srcPath, dstScr + "/" + nm)) ok = false;
          }
        }
        closedir(d);
      }
    }
  }
  if (!ok || rename(tmpDir.c_str(), backupDir.c_str()) != 0) {
    removeTree(tmpDir);
    return false;
  }
  return true;
}

void migrateLegacyProject(AAssetManager* am, const std::string& rootDir) {
  std::string base = expBaseDir(rootDir);
  std::string marker = base + "/.migrated";
  if (fileExists(marker)) return;

  // Back up the existing project first; if copying fails, stop and do not migrate.
  if (!backupLegacyFiles(rootDir)) return;

  mkdirIfNeeded(base);

  // Preserve global keyboard preference if it previously lived inside scripts/.
  std::string oldKb = rootDir + "/scripts/kb2.cfg";
  std::string newKb = rootDir + "/kb2.cfg";
  if (fileExists(oldKb) && !fileExists(newKb)) copyFile(oldKb, newKb);

  // Materialize the existing single project without deleting any legacy files.
  std::string id = uniqueId(base, "My Project");
  std::string dir = base + "/" + id;
  std::string scrDir = dir + "/scripts";
  if (!mkdirIfNeeded(dir) || !mkdirIfNeeded(scrDir)) return;

  Scene sc;
  setScriptFallbackAssets(true);
  loadScene(am, "game.txt", sc);
  std::string legacyLevel = rootDir + "/level.txt";
  if (fileExists(legacyLevel)) loadLevel(am, legacyLevel, sc);
  bool okLevel = saveLevel(dir + "/level.txt", sc);

  Settings st;
  st.sunElev = sc.sunElev;
  st.sunAz = sc.sunAz;
  std::string legacySet = rootDir + "/settings.txt";
  if (fileExists(legacySet)) loadSettings(legacySet, st);
  saveSettings(dir + "/settings.txt", st);

  // Copy built-in .zyo assets first, then overlay any user-edited or newly created .zyo scripts.
  if (am) {
    AAssetDir* ad = AAssetManager_openDir(am, "");
    if (ad) {
      const char* nm;
      while ((nm = AAssetDir_getNextFileName(ad)) != nullptr) {
        if (!endsZyo(nm)) continue;
        AAsset* a = AAssetManager_open(am, nm, AASSET_MODE_BUFFER);
        if (!a) continue;
        std::string txt((const char*)AAsset_getBuffer(a), AAsset_getLength(a));
        AAsset_close(a);
        writeText(scrDir + "/" + nm, txt);
      }
      AAssetDir_close(ad);
    }
  }
  std::string oldScr = rootDir + "/scripts";
  DIR* d = opendir(oldScr.c_str());
  if (d) {
    while (dirent* e = readdir(d)) {
      std::string nm = e->d_name;
      if (endsZyo(nm)) copyFile(oldScr + "/" + nm, scrDir + "/" + nm);
    }
    closedir(d);
  }

  ExpInfo info;
  info.id = id;
  info.name = "My Project";
  info.templ = "Imported";
  info.updated = (long long)time(nullptr);
  if (okLevel && writeMeta(dir, info)) writeText(marker, id + "\n");
}

std::vector<ExpInfo> listExperiences(const std::string& rootDir) {
  std::vector<ExpInfo> out;
  std::string base = expBaseDir(rootDir);
  DIR* d = opendir(base.c_str());
  if (!d) return out;
  while (dirent* e = readdir(d)) {
    std::string id = e->d_name;
    if (!validId(id)) continue;
    std::string dir = base + "/" + id;
    struct stat st;
    if (stat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) continue;
    ExpInfo info;
    if (readMeta(dir, id, info)) out.push_back(info);
  }
  closedir(d);
  std::sort(out.begin(), out.end(), [](const ExpInfo& a, const ExpInfo& b) {
    if (a.updated != b.updated) return a.updated > b.updated;
    return a.name < b.name;
  });
  return out;
}

bool createExperience(const std::string& rootDir, const std::string& name, int tmpl, std::string& outId, std::string& err) {
  std::string clean = cleanName(name);
  if (clean.empty()) { err = "Enter a name first"; return false; }
  if (tmpl < 0 || tmpl > 2) tmpl = 1;
  static const char* TN[3] = {"Empty", "Baseplate", "Obby"};

  std::string base = expBaseDir(rootDir);
  if (!mkdirIfNeeded(base)) { err = "Could not create folder"; return false; }
  std::string id = uniqueId(base, clean);
  std::string dir = base + "/" + id;
  if (!mkdirIfNeeded(dir) || !mkdirIfNeeded(dir + "/scripts")) { err = "Could not create experience"; return false; }
  mkdirIfNeeded(dir + "/models");

  Scene sc;
  buildTemplateScene(tmpl, sc);
  if (!saveLevel(dir + "/level.txt", sc)) { err = "Could not save scene"; removeTree(dir); return false; }

  Settings st;
  st.sunElev = sc.sunElev;
  st.sunAz = sc.sunAz;
  saveSettings(dir + "/settings.txt", st);

  ExpInfo info;
  info.id = id;
  info.name = clean;
  info.templ = TN[tmpl];
  info.updated = (long long)time(nullptr);
  if (!writeMeta(dir, info)) { err = "Could not save info"; removeTree(dir); return false; }

  outId = id;
  return true;
}

bool renameExperience(const std::string& rootDir, const std::string& id, const std::string& newName, std::string& err) {
  if (!validId(id)) { err = "Invalid experience"; return false; }
  std::string clean = cleanName(newName);
  if (clean.empty()) { err = "Enter a name first"; return false; }
  std::string dir = expDir(rootDir, id);
  ExpInfo info;
  if (!readMeta(dir, id, info)) { err = "Experience not found"; return false; }
  info.name = clean;
  info.updated = (long long)time(nullptr);
  if (!writeMeta(dir, info)) { err = "Could not rename"; return false; }
  return true;
}

bool deleteExperience(const std::string& rootDir, const std::string& id) {
  if (!validId(id)) return false;
  return removeTree(expDir(rootDir, id));
}

void touchExperience(const std::string& rootDir, const std::string& id) {
  if (!validId(id)) return;
  std::string dir = expDir(rootDir, id);
  ExpInfo info;
  if (!readMeta(dir, id, info)) return;
  info.updated = (long long)time(nullptr);
  writeMeta(dir, info);
}
