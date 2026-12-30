// Minimal self-contained glTF 2.0 binary (.glb) loader.
// Supports node transforms, indexed/non-indexed triangle primitives, flat normal generation,
// and pbrMetallicRoughness.baseColorFactor baked into per-vertex colors.
#include "engine.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {

static uint32_t readU32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint16_t readU16(const uint8_t* p) {
  return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}
static float readF32(const uint8_t* p) {
  float f = 0;
  memcpy(&f, p, 4);
  return f;
}

// ------------------------------------------------------------ tiny JSON parser
struct JVal {
  enum T { JNULL, JBOOL, JNUM, JSTR, JARR, JOBJ } t = JNULL;
  bool b = false;
  double n = 0;
  std::string s;
  std::vector<JVal> arr;
  std::map<std::string, JVal> obj;

  const JVal* get(const char* k) const {
    if (t != JOBJ) return nullptr;
    auto it = obj.find(k);
    return it == obj.end() ? nullptr : &it->second;
  }
  const JVal* at(size_t i) const { return (t == JARR && i < arr.size()) ? &arr[i] : nullptr; }
  double num(double def = 0) const { return t == JNUM ? n : def; }
  int asInt(int def = -1) const { return t == JNUM ? (int)n : def; }
};

struct JsonParser {
  const char* s = nullptr;
  size_t len = 0, p = 0;
  int depth = 0;

  void ws() {
    while (p < len && (s[p] == ' ' || s[p] == '\t' || s[p] == '\r' || s[p] == '\n')) p++;
  }
  bool parseHex4(uint32_t& out) {
    if (p + 4 > len) return false;
    out = 0;
    for (int i = 0; i < 4; i++) {
      char c = s[p++];
      out <<= 4;
      if (c >= '0' && c <= '9') out |= (uint32_t)(c - '0');
      else if (c >= 'a' && c <= 'f') out |= (uint32_t)(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F') out |= (uint32_t)(c - 'A' + 10);
      else return false;
    }
    return true;
  }
  bool parseStr(std::string& out) {
    if (p >= len || s[p] != '"') return false;
    p++;
    out.clear();
    while (p < len) {
      char c = s[p++];
      if (c == '"') return true;
      if (c == '\\') {
        if (p >= len) return false;
        char e = s[p++];
        if (e == '"' || e == '\\' || e == '/') out += e;
        else if (e == 'b') out += '\b';
        else if (e == 'f') out += '\f';
        else if (e == 'n') out += '\n';
        else if (e == 'r') out += '\r';
        else if (e == 't') out += '\t';
        else if (e == 'u') {
          uint32_t cp = 0;
          if (!parseHex4(cp)) return false;
          out += (cp < 128) ? (char)cp : '?';
        } else return false;
      } else {
        out += c;
      }
    }
    return false;
  }
  bool parse(JVal& v) {
    ws();
    if (p >= len || depth > 64) return false;
    char c = s[p];
    if (c == '{') {
      p++; depth++;
      v.t = JVal::JOBJ;
      ws();
      if (p < len && s[p] == '}') { p++; depth--; return true; }
      for (;;) {
        ws();
        std::string key;
        if (!parseStr(key)) return false;
        ws();
        if (p >= len || s[p] != ':') return false;
        p++;
        JVal child;
        if (!parse(child)) return false;
        v.obj[key] = std::move(child);
        ws();
        if (p >= len) return false;
        if (s[p] == '}') { p++; depth--; return true; }
        if (s[p] != ',') return false;
        p++;
      }
    }
    if (c == '[') {
      p++; depth++;
      v.t = JVal::JARR;
      ws();
      if (p < len && s[p] == ']') { p++; depth--; return true; }
      for (;;) {
        JVal child;
        if (!parse(child)) return false;
        v.arr.push_back(std::move(child));
        ws();
        if (p >= len) return false;
        if (s[p] == ']') { p++; depth--; return true; }
        if (s[p] != ',') return false;
        p++;
      }
    }
    if (c == '"') { v.t = JVal::JSTR; return parseStr(v.s); }
    if (c == 't' && p + 4 <= len && memcmp(s + p, "true", 4) == 0) { p += 4; v.t = JVal::JBOOL; v.b = true; return true; }
    if (c == 'f' && p + 5 <= len && memcmp(s + p, "false", 5) == 0) { p += 5; v.t = JVal::JBOOL; v.b = false; return true; }
    if (c == 'n' && p + 4 <= len && memcmp(s + p, "null", 4) == 0) { p += 4; v.t = JVal::JNULL; return true; }
    if (c == '-' || isdigit((unsigned char)c)) {
      std::string numStr(s + p, std::min<size_t>(64, len - p));
      char* end = nullptr;
      v.n = strtod(numStr.c_str(), &end);
      if (end == numStr.c_str()) return false;
      p += (size_t)(end - numStr.c_str());
      v.t = JVal::JNUM;
      return true;
    }
    return false;
  }
};

// ------------------------------------------------------------ column-major 4x4 helpers
static void matIdent(float* m) {
  memset(m, 0, 16 * sizeof(float));
  m[0] = m[5] = m[10] = m[15] = 1.f;
}
static void matMul(float* o, const float* a, const float* b) {
  float r[16];
  for (int c = 0; c < 4; c++)
    for (int row = 0; row < 4; row++) {
      float sum = 0;
      for (int k = 0; k < 4; k++) sum += a[k * 4 + row] * b[c * 4 + k];
      r[c * 4 + row] = sum;
    }
  memcpy(o, r, sizeof r);
}
static void xformPt(const float* m, const float* p, float* o) {
  o[0] = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12];
  o[1] = m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13];
  o[2] = m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14];
}
// Normal matrix = cofactor transpose of upper 3x3 (handles non-uniform scale).
static void xformNorm(const float* m, const float* n, float* o) {
  float a00 = m[0], a01 = m[4], a02 = m[8];
  float a10 = m[1], a11 = m[5], a12 = m[9];
  float a20 = m[2], a21 = m[6], a22 = m[10];
  float c00 = a11 * a22 - a12 * a21, c01 = a12 * a20 - a10 * a22, c02 = a10 * a21 - a11 * a20;
  float c10 = a02 * a21 - a01 * a22, c11 = a00 * a22 - a02 * a20, c12 = a01 * a20 - a00 * a21;
  float c20 = a01 * a12 - a02 * a11, c21 = a02 * a10 - a00 * a12, c22 = a00 * a11 - a01 * a10;
  float x = c00 * n[0] + c01 * n[1] + c02 * n[2];
  float y = c10 * n[0] + c11 * n[1] + c12 * n[2];
  float z = c20 * n[0] + c21 * n[1] + c22 * n[2];
  float l = sqrtf(x * x + y * y + z * z);
  if (l > 1e-8f) { o[0] = x / l; o[1] = y / l; o[2] = z / l; }
  else { o[0] = 0; o[1] = 1; o[2] = 0; }
}

static void nodeMatrix(const JVal& node, float* m) {
  matIdent(m);
  if (const JVal* mat = node.get("matrix")) {
    if (mat->t == JVal::JARR && mat->arr.size() == 16) {
      for (int i = 0; i < 16; i++) m[i] = (float)mat->arr[i].num(0);
      return;
    }
  }
  float tx = 0, ty = 0, tz = 0, sx = 1, sy = 1, sz = 1;
  float qx = 0, qy = 0, qz = 0, qw = 1;
  if (const JVal* tr = node.get("translation")) {
    if (tr->t == JVal::JARR && tr->arr.size() == 3) {
      tx = (float)tr->arr[0].num(0); ty = (float)tr->arr[1].num(0); tz = (float)tr->arr[2].num(0);
    }
  }
  if (const JVal* rot = node.get("rotation")) {
    if (rot->t == JVal::JARR && rot->arr.size() == 4) {
      qx = (float)rot->arr[0].num(0); qy = (float)rot->arr[1].num(0);
      qz = (float)rot->arr[2].num(0); qw = (float)rot->arr[3].num(1);
    }
  }
  if (const JVal* sc = node.get("scale")) {
    if (sc->t == JVal::JARR && sc->arr.size() == 3) {
      sx = (float)sc->arr[0].num(1); sy = (float)sc->arr[1].num(1); sz = (float)sc->arr[2].num(1);
    }
  }
  float xx = qx * qx, yy = qy * qy, zz = qz * qz;
  float xy = qx * qy, xz = qx * qz, yz = qy * qz;
  float wx = qw * qx, wy = qw * qy, wz = qw * qz;
  m[0] = (1 - 2 * (yy + zz)) * sx; m[1] = (2 * (xy + wz)) * sx;     m[2] = (2 * (xz - wy)) * sx;
  m[4] = (2 * (xy - wz)) * sy;     m[5] = (1 - 2 * (xx + zz)) * sy; m[6] = (2 * (yz + wx)) * sy;
  m[8] = (2 * (xz + wy)) * sz;     m[9] = (2 * (yz - wx)) * sz;     m[10] = (1 - 2 * (xx + yy)) * sz;
  m[12] = tx; m[13] = ty; m[14] = tz; m[15] = 1;
}

struct GlbCtx {
  const JVal* root = nullptr;
  const uint8_t* bin = nullptr;
  size_t binLen = 0;
  MeshData* out = nullptr;
  std::string err;
  std::vector<char> visiting;
  size_t triCount = 0;
};

struct AccView {
  const uint8_t* data = nullptr;
  size_t count = 0;
  size_t stride = 0;
  int comp = 0;
  int numComp = 0;
};

static bool getAccessor(const GlbCtx& ctx, int idx, AccView& av) {
  const JVal* accs = ctx.root->get("accessors");
  const JVal* bvs = ctx.root->get("bufferViews");
  if (!accs || !bvs || idx < 0 || !accs->at((size_t)idx)) return false;
  const JVal& acc = *accs->at((size_t)idx);
  const JVal* bvIdxV = acc.get("bufferView");
  if (!bvIdxV) return false;
  int bvIdx = bvIdxV->asInt(-1);
  if (bvIdx < 0 || !bvs->at((size_t)bvIdx)) return false;
  const JVal& bv = *bvs->at((size_t)bvIdx);
  if (bv.get("buffer") && bv.get("buffer")->asInt(0) != 0) return false;

  const JVal* compV = acc.get("componentType");
  const JVal* countV = acc.get("count");
  const JVal* typeV = acc.get("type");
  if (!compV || !countV || !typeV || typeV->t != JVal::JSTR) return false;

  int comp = compV->asInt(0);
  int compSize = (comp == 5120 || comp == 5121) ? 1 : (comp == 5122 || comp == 5123) ? 2 : (comp == 5125 || comp == 5126) ? 4 : 0;
  int numComp = typeV->s == "SCALAR" ? 1 : typeV->s == "VEC2" ? 2 : typeV->s == "VEC3" ? 3 : typeV->s == "VEC4" ? 4 : 0;
  if (compSize == 0 || numComp == 0) return false;

  size_t count = (size_t)std::max(0, countV->asInt(0));
  size_t bvOff = bv.get("byteOffset") ? (size_t)std::max(0, bv.get("byteOffset")->asInt(0)) : 0;
  size_t bvLen = bv.get("byteLength") ? (size_t)std::max(0, bv.get("byteLength")->asInt(0)) : 0;
  size_t accOff = acc.get("byteOffset") ? (size_t)std::max(0, acc.get("byteOffset")->asInt(0)) : 0;
  size_t elemSize = (size_t)(compSize * numComp);
  size_t stride = bv.get("byteStride") ? (size_t)std::max(0, bv.get("byteStride")->asInt(0)) : elemSize;
  if (stride < elemSize) return false;
  if (bvOff > ctx.binLen || bvLen > ctx.binLen - bvOff) return false;
  if (accOff > bvLen) return false;
  if (count > 0) {
    size_t avail = bvLen - accOff;
    if (count - 1 > avail / stride) return false;
    if (elemSize > avail - (count - 1) * stride) return false;
  }
  av.data = ctx.bin + bvOff + accOff;
  av.count = count;
  av.stride = stride;
  av.comp = comp;
  av.numComp = numComp;
  return true;
}

static void materialColor(const GlbCtx& ctx, int matIdx, float col[3]) {
  col[0] = col[1] = col[2] = 1.f;
  const JVal* mats = ctx.root->get("materials");
  if (!mats || matIdx < 0 || !mats->at((size_t)matIdx)) return;
  const JVal* pbr = mats->at((size_t)matIdx)->get("pbrMetallicRoughness");
  const JVal* cf = pbr ? pbr->get("baseColorFactor") : nullptr;
  if (!cf || cf->t != JVal::JARR || cf->arr.size() < 3) return;
  for (int i = 0; i < 3; i++) {
    float lin = std::min(1.f, std::max(0.f, (float)cf->arr[i].num(1.0)));
    col[i] = powf(lin, 1.f / 2.2f);  // OBJ_FS converts sRGB -> linear
  }
}

static bool addPrimitive(GlbCtx& ctx, const JVal& prim, const float* worldM) {
  int mode = prim.get("mode") ? prim.get("mode")->asInt(4) : 4;
  if (mode != 4) return true;  // skip non-triangle primitives cleanly
  const JVal* attrs = prim.get("attributes");
  const JVal* posIdxV = attrs ? attrs->get("POSITION") : nullptr;
  if (!posIdxV) return true;
  AccView pos;
  if (!getAccessor(ctx, posIdxV->asInt(-1), pos) || pos.comp != 5126 || pos.numComp != 3) {
    ctx.err = "Invalid POSITION accessor";
    return false;
  }

  AccView norm;
  bool hasNorm = false;
  if (const JVal* nIdxV = attrs->get("NORMAL")) {
    hasNorm = getAccessor(ctx, nIdxV->asInt(-1), norm) && norm.comp == 5126 && norm.numComp == 3 && norm.count == pos.count;
  }

  std::vector<uint32_t> idxs;
  if (const JVal* iV = prim.get("indices")) {
    AccView ia;
    if (!getAccessor(ctx, iV->asInt(-1), ia) || ia.numComp != 1) {
      ctx.err = "Invalid index accessor";
      return false;
    }
    idxs.reserve(ia.count);
    for (size_t i = 0; i < ia.count; i++) {
      const uint8_t* ptr = ia.data + i * ia.stride;
      uint32_t v = ia.comp == 5121 ? ptr[0] : ia.comp == 5123 ? readU16(ptr) : ia.comp == 5125 ? readU32(ptr) : UINT32_MAX;
      if (v >= pos.count) { ctx.err = "Index out of range"; return false; }
      idxs.push_back(v);
    }
  } else {
    idxs.reserve(pos.count);
    for (size_t i = 0; i < pos.count; i++) idxs.push_back((uint32_t)i);
  }

  float col[3];
  int matIdx = prim.get("material") ? prim.get("material")->asInt(-1) : -1;
  materialColor(ctx, matIdx, col);

  const size_t tris = idxs.size() / 3;
  if (ctx.triCount + tris > 250000) { ctx.err = "Model has too many triangles"; return false; }
  ctx.triCount += tris;

  auto& outV = ctx.out->verts;
  auto& outI = ctx.out->idxs;
  for (size_t t = 0; t < tris; t++) {
    uint32_t i0 = idxs[t * 3], i1 = idxs[t * 3 + 1], i2 = idxs[t * 3 + 2];
    float p[3][3], n[3][3];
    uint32_t ii[3] = {i0, i1, i2};
    for (int k = 0; k < 3; k++) {
      const uint8_t* pp = pos.data + ii[k] * pos.stride;
      float lp[3] = {readF32(pp), readF32(pp + 4), readF32(pp + 8)};
      xformPt(worldM, lp, p[k]);
      if (hasNorm) {
        const uint8_t* np = norm.data + ii[k] * norm.stride;
        float ln[3] = {readF32(np), readF32(np + 4), readF32(np + 8)};
        xformNorm(worldM, ln, n[k]);
      }
    }
    if (!hasNorm) {
      float e1[3] = {p[1][0] - p[0][0], p[1][1] - p[0][1], p[1][2] - p[0][2]};
      float e2[3] = {p[2][0] - p[0][0], p[2][1] - p[0][1], p[2][2] - p[0][2]};
      float fn[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
      float fl = sqrtf(fn[0] * fn[0] + fn[1] * fn[1] + fn[2] * fn[2]);
      if (fl > 1e-8f) { fn[0] /= fl; fn[1] /= fl; fn[2] /= fl; }
      else { fn[0] = 0; fn[1] = 1; fn[2] = 0; }
      for (int k = 0; k < 3; k++) memcpy(n[k], fn, sizeof fn);
    }
    for (int k = 0; k < 3; k++) {
      uint32_t vi = (uint32_t)(outV.size() / 9);
      outV.push_back(p[k][0]); outV.push_back(p[k][1]); outV.push_back(p[k][2]);
      outV.push_back(n[k][0]); outV.push_back(n[k][1]); outV.push_back(n[k][2]);
      outV.push_back(col[0]);  outV.push_back(col[1]);  outV.push_back(col[2]);
      outI.push_back(vi);
    }
  }
  return true;
}

static bool visitNode(GlbCtx& ctx, int idx, const float* parentM, int depth) {
  if (depth > 64) { ctx.err = "Node hierarchy too deep"; return false; }
  const JVal* nodes = ctx.root->get("nodes");
  if (!nodes || idx < 0 || !nodes->at((size_t)idx)) return true;
  if (ctx.visiting[(size_t)idx]) { ctx.err = "Cyclic node hierarchy"; return false; }
  ctx.visiting[(size_t)idx] = 1;

  const JVal& node = *nodes->at((size_t)idx);
  float localM[16], worldM[16];
  nodeMatrix(node, localM);
  matMul(worldM, parentM, localM);

  if (const JVal* meshV = node.get("mesh")) {
    const JVal* meshes = ctx.root->get("meshes");
    int mi = meshV->asInt(-1);
    if (meshes && mi >= 0 && meshes->at((size_t)mi)) {
      if (const JVal* prims = meshes->at((size_t)mi)->get("primitives")) {
        if (prims->t == JVal::JARR) {
          for (const JVal& pr : prims->arr) {
            if (!addPrimitive(ctx, pr, worldM)) { ctx.visiting[(size_t)idx] = 0; return false; }
          }
        }
      }
    }
  }
  if (const JVal* ch = node.get("children")) {
    if (ch->t == JVal::JARR) {
      for (const JVal& c : ch->arr) {
        if (!visitNode(ctx, c.asInt(-1), worldM, depth + 1)) { ctx.visiting[(size_t)idx] = 0; return false; }
      }
    }
  }
  ctx.visiting[(size_t)idx] = 0;
  return true;
}

}  // namespace

bool loadGlb(const std::string& path, MeshData& out, std::string& err) {
  out = MeshData();
  FILE* f = fopen(path.c_str(), "rb");
  if (!f) { err = "Could not open .glb"; return false; }
  fseek(f, 0, SEEK_END);
  long sz = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (sz < 20 || sz > 16L * 1024L * 1024L) { fclose(f); err = "Invalid .glb file size"; return false; }
  std::vector<uint8_t> buf((size_t)sz);
  size_t got = fread(buf.data(), 1, buf.size(), f);
  fclose(f);
  if (got != buf.size()) { err = "Could not read .glb"; return false; }

  uint32_t magic = readU32(buf.data());
  uint32_t version = readU32(buf.data() + 4);
  uint32_t totalLen = readU32(buf.data() + 8);
  if (magic != 0x46546C67u || version != 2u || totalLen > buf.size() || totalLen < 20) {
    err = "Not a valid glTF 2.0 .glb";
    return false;
  }

  const char* jsonPtr = nullptr;
  size_t jsonLen = 0;
  const uint8_t* binPtr = nullptr;
  size_t binLen = 0;
  size_t off = 12;
  while (off + 8 <= totalLen) {
    uint32_t chunkLen = readU32(buf.data() + off);
    uint32_t chunkType = readU32(buf.data() + off + 4);
    off += 8;
    if (chunkLen > totalLen - off) { err = "Corrupt .glb chunk"; return false; }
    if (chunkType == 0x4E4F534Au && !jsonPtr) { jsonPtr = (const char*)(buf.data() + off); jsonLen = chunkLen; }
    else if (chunkType == 0x004E4942u && !binPtr) { binPtr = buf.data() + off; binLen = chunkLen; }
    off += chunkLen;
  }
  if (!jsonPtr) { err = "Missing JSON chunk"; return false; }

  JVal root;
  JsonParser jp;
  jp.s = jsonPtr;
  jp.len = jsonLen;
  if (!jp.parse(root) || root.t != JVal::JOBJ) { err = "Invalid glTF JSON"; return false; }

  const JVal* nodes = root.get("nodes");
  if (!nodes || nodes->t != JVal::JARR || nodes->arr.empty()) { err = "No nodes in .glb"; return false; }

  GlbCtx ctx;
  ctx.root = &root;
  ctx.bin = binPtr;
  ctx.binLen = binLen;
  ctx.out = &out;
  ctx.visiting.assign(nodes->arr.size(), 0);

  std::vector<int> roots;
  const JVal* scenes = root.get("scenes");
  int scIdx = root.get("scene") ? root.get("scene")->asInt(0) : 0;
  if (scenes && scIdx >= 0 && scenes->at((size_t)scIdx)) {
    if (const JVal* sn = scenes->at((size_t)scIdx)->get("nodes")) {
      if (sn->t == JVal::JARR) for (const JVal& v : sn->arr) roots.push_back(v.asInt(-1));
    }
  }
  if (roots.empty()) {
    std::vector<char> hasParent(nodes->arr.size(), 0);
    for (const JVal& n : nodes->arr) {
      if (const JVal* ch = n.get("children")) {
        if (ch->t == JVal::JARR) {
          for (const JVal& c : ch->arr) {
            int ci = c.asInt(-1);
            if (ci >= 0 && (size_t)ci < hasParent.size()) hasParent[(size_t)ci] = 1;
          }
        }
      }
    }
    for (size_t i = 0; i < nodes->arr.size(); i++) if (!hasParent[i]) roots.push_back((int)i);
  }

  float ident[16];
  matIdent(ident);
  for (int ri : roots) {
    if (!visitNode(ctx, ri, ident, 0)) { err = ctx.err; return false; }
  }
  if (out.verts.empty() || out.idxs.empty()) { err = "No triangle mesh found"; return false; }

  // Normalize into unit box [-0.5, 0.5]^3 so renderer, picker, physics, and gizmos all align.
  float mn[3] = {1e30f, 1e30f, 1e30f}, mx[3] = {-1e30f, -1e30f, -1e30f};
  for (size_t i = 0; i < out.verts.size(); i += 9) {
    for (int k = 0; k < 3; k++) {
      mn[k] = std::min(mn[k], out.verts[i + k]);
      mx[k] = std::max(mx[k], out.verts[i + k]);
    }
  }
  float cen[3], ext[3];
  for (int k = 0; k < 3; k++) {
    cen[k] = 0.5f * (mn[k] + mx[k]);
    ext[k] = std::max(1e-4f, mx[k] - mn[k]);
    out.size[k] = ext[k];
  }
  for (size_t i = 0; i < out.verts.size(); i += 9) {
    for (int k = 0; k < 3; k++) out.verts[i + k] = (out.verts[i + k] - cen[k]) / ext[k];
  }
  return true;
}
