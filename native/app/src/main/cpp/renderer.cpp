#include "engine.h"
#include <GLES3/gl3.h>
#include <android/log.h>
#include <algorithm>
#include <cmath>
#include <vector>

#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "minity", __VA_ARGS__)

Quality qualityInfo(int q) {
  //                          scale  shadow  pcf  specular
  static const Quality T[4] = {{.5f, 0, 0, 0}, {.75f, 1024, 0, 1}, {1.f, 2048, 1, 1}, {1.25f, 4096, 2, 1}};
  if (q < 0) q = 0;
  if (q > 3) q = 3;
  return T[q];
}

static const char* OBJ_VS = R"(#version 300 es
layout(location=0) in vec3 aP;
layout(location=1) in vec3 aN;
layout(location=2) in vec3 aC;
uniform mat4 uVP;
uniform mat4 uM;
out vec3 vN;
out vec3 vW;
out vec3 vC;
void main() {
  vec4 w = uM * vec4(aP, 1.0);
  vW = w.xyz;
  vN = mat3(uM) * aN;
  vC = aC;
  gl_Position = uVP * w;
}
)";

static const char* OBJ_FS = R"(#version 300 es
precision highp float;
precision highp sampler2DShadow;
in vec3 vN;
in vec3 vW;
in vec3 vC;
uniform vec3 uCol;
uniform vec3 uSun;
uniform vec3 uCam;
uniform vec3 uSky;
uniform mat4 uLVP;
uniform sampler2DShadow uShadow;
uniform int uSh;
uniform int uPcf;
uniform float uTexel;
uniform float uStr;
uniform float uBright;
uniform int uSpec;
out vec4 o;

float shadowAt(vec3 wp, float ndl) {
  if (uSh == 0) return 1.0;
  vec4 s = uLVP * vec4(wp, 1.0);
  vec3 p = s.xyz / s.w * 0.5 + 0.5;
  if (p.x < 0.0 || p.x > 1.0 || p.y < 0.0 || p.y > 1.0 || p.z > 1.0) return 1.0;
  float bias = 0.0006 + 0.0015 * (1.0 - ndl);
  float sum = 0.0;
  float cnt = 0.0;
  for (int x = -uPcf; x <= uPcf; x++) {
    for (int y = -uPcf; y <= uPcf; y++) {
      sum += texture(uShadow, vec3(p.xy + vec2(float(x), float(y)) * uTexel, p.z - bias));
      cnt += 1.0;
    }
  }
  return sum / cnt;
}

void main() {
  vec3 n = normalize(vN);
  vec3 albedo = pow(uCol * vC, vec3(2.2));
  float d = max(dot(n, uSun), 0.0);
  float sh = (d > 0.0) ? shadowAt(vW + n * 0.04, d) : 1.0;
  vec3 amb = mix(vec3(0.05, 0.05, 0.04), vec3(0.14, 0.2, 0.34), n.y * 0.5 + 0.5);
  vec3 v = normalize(uCam - vW);
  vec3 h = normalize(uSun + v);
  float sp = (uSpec == 1) ? pow(max(dot(n, h), 0.0), 48.0) * 0.25 : 0.0;
  vec3 c = albedo * (amb + d * sh * vec3(1.0, 0.95, 0.82) * 1.3 * uStr) + sp * d * sh * uStr;
  c *= uBright;
  c = pow(c, vec3(1.0 / 2.2));
  float f = clamp((length(uCam - vW) - 25.0) / 125.0, 0.0, 1.0);
  o = vec4(mix(c, uSky * uBright, f), 1.0);
}
)";

static const char* SKY_VS = R"(#version 300 es
uniform vec3 uR;
uniform vec3 uU;
uniform vec3 uF;
uniform vec2 uT;
out vec3 vD;
void main() {
  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
  vec2 q = p * 2.0 - 1.0;
  gl_Position = vec4(q, 1.0, 1.0);
  vD = uF + uR * (q.x * uT.x) + uU * (q.y * uT.y);
}
)";

static const char* SKY_FS = R"(#version 300 es
precision highp float;
in vec3 vD;
uniform vec3 uSun;
uniform float uBright;
out vec4 o;
void main() {
  vec3 d = normalize(vD);
  vec3 hor = vec3(0.62, 0.75, 0.90);
  vec3 zen = vec3(0.18, 0.38, 0.78);
  vec3 c = mix(hor, zen, pow(clamp(d.y, 0.0, 1.0), 0.5));
  c = mix(c, vec3(0.42, 0.56, 0.37), clamp(-d.y * 8.0, 0.0, 1.0));
  float s = max(dot(d, uSun), 0.0);
  c += vec3(1.0, 0.85, 0.6) * pow(s, 8.0) * 0.25;
  c += vec3(1.0, 0.95, 0.8) * smoothstep(0.9995, 0.9999, s) * 3.0;
  o = vec4(min(c * uBright, vec3(1.0)), 1.0);
}
)";

static const char* DEPTH_VS = R"(#version 300 es
layout(location=0) in vec3 aP;
uniform mat4 uLVP;
uniform mat4 uM;
void main() { gl_Position = uLVP * uM * vec4(aP, 1.0); }
)";

static const char* DEPTH_FS = R"(#version 300 es
precision mediump float;
void main() {}
)";

static const char* GIZ_VS = R"(#version 300 es
layout(location=0) in vec3 aP;
uniform mat4 uVP;
uniform mat4 uM;
void main() { gl_Position = uVP * uM * vec4(aP, 1.0); }
)";

static const char* GIZ_FS = R"(#version 300 es
precision mediump float;
uniform vec3 uCol;
out vec4 o;
void main() { o = vec4(uCol, 1.0); }
)";

static const char* PRESENT_VS = R"(#version 300 es
out vec2 vUV;
void main() {
  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
  vUV = p;
  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

static const char* PRESENT_FS = R"(#version 300 es
precision highp float;
in vec2 vUV;
uniform sampler2D uTex;
out vec4 o;
void main() { o = texture(uTex, vUV); }
)";

static GLuint compile(GLenum type, const char* src) {
  GLuint s = glCreateShader(type);
  glShaderSource(s, 1, &src, nullptr);
  glCompileShader(s);
  GLint ok = 0;
  glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) { char b[512]; glGetShaderInfoLog(s, 512, nullptr, b); LOGE("shader: %s", b); }
  return s;
}

unsigned linkProgram(const char* vs, const char* fs) {
  GLuint p = glCreateProgram();
  glAttachShader(p, compile(GL_VERTEX_SHADER, vs));
  glAttachShader(p, compile(GL_FRAGMENT_SHADER, fs));
  glLinkProgram(p);
  GLint ok = 0;
  glGetProgramiv(p, GL_LINK_STATUS, &ok);
  if (!ok) { char b[512]; glGetProgramInfoLog(p, 512, nullptr, b); LOGE("link: %s", b); return 0; }
  return p;
}

static Mesh makeMesh(const std::vector<float>& v, const std::vector<unsigned short>& idx) {
  Mesh m;
  glGenVertexArrays(1, &m.vao);
  glBindVertexArray(m.vao);
  glGenBuffers(1, &m.vbo);
  glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
  glBufferData(GL_ARRAY_BUFFER, v.size() * sizeof(float), v.data(), GL_STATIC_DRAW);
  glGenBuffers(1, &m.ibo);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ibo);
  glBufferData(GL_ELEMENT_ARRAY_BUFFER, idx.size() * sizeof(unsigned short), idx.data(), GL_STATIC_DRAW);
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 24, (void*)0);
  glEnableVertexAttribArray(1);
  glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 24, (void*)12);
  m.count = (int)idx.size();
  glBindVertexArray(0);
  return m;
}

static Mesh makeCube() {
  std::vector<float> v;
  std::vector<unsigned short> idx;
  const float N[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
  for (int f = 0; f < 6; f++) {
    const float* n = N[f];
    float u[3] = {0, 0, 0}, w[3];
    u[(f / 2 + 1) % 3] = 1;
    w[0] = n[1] * u[2] - n[2] * u[1];
    w[1] = n[2] * u[0] - n[0] * u[2];
    w[2] = n[0] * u[1] - n[1] * u[0];
    unsigned short base = (unsigned short)(v.size() / 6);
    for (int k = 0; k < 4; k++) {
      float su = (k & 1) ? .5f : -.5f, sw = (k & 2) ? .5f : -.5f;
      for (int c = 0; c < 3; c++) v.push_back(n[c] * .5f + u[c] * su + w[c] * sw);
      for (int c = 0; c < 3; c++) v.push_back(n[c]);
    }
    unsigned short q[6] = {0, 1, 2, 1, 3, 2};
    for (int k = 0; k < 6; k++) idx.push_back(base + q[k]);
  }
  return makeMesh(v, idx);
}

static Mesh makeSphere() {
  const int S = 16, L = 32;
  const float PI = 3.14159265f;
  std::vector<float> v;
  std::vector<unsigned short> idx;
  for (int a = 0; a <= S; a++)
    for (int b = 0; b <= L; b++) {
      float th = a * PI / S, ph = b * 2 * PI / L;
      float x = sinf(th) * cosf(ph), y = cosf(th), z = sinf(th) * sinf(ph);
      v.push_back(x * .5f); v.push_back(y * .5f); v.push_back(z * .5f);
      v.push_back(x); v.push_back(y); v.push_back(z);
    }
  for (int a = 0; a < S; a++)
    for (int b = 0; b < L; b++) {
      unsigned short i0 = (unsigned short)(a * (L + 1) + b), i1 = (unsigned short)(i0 + L + 1);
      unsigned short t[6] = {i0, i1, (unsigned short)(i0 + 1), (unsigned short)(i0 + 1), i1, (unsigned short)(i1 + 1)};
      for (int k = 0; k < 6; k++) idx.push_back(t[k]);
    }
  return makeMesh(v, idx);
}

static Mesh makeCapsule() {
  // radius 0.3, total height 1.8, feet at y = 0
  const int S = 12, L = 24;
  const float PI = 3.14159265f, R = 0.3f, H = 1.8f, off = H / 2 - R;
  std::vector<float> v;
  std::vector<unsigned short> idx;
  int rings = 0;
  for (int pass = 0; pass < 2; pass++) {
    int a0 = pass == 0 ? 0 : S / 2, a1 = pass == 0 ? S / 2 : S;
    for (int a = a0; a <= a1; a++, rings++) {
      float th = a * PI / S, y0 = (pass == 0 ? off : -off) + H / 2;
      for (int b = 0; b <= L; b++) {
        float ph = b * 2 * PI / L;
        float x = sinf(th) * cosf(ph), y = cosf(th), z = sinf(th) * sinf(ph);
        v.push_back(x * R); v.push_back(y * R + y0); v.push_back(z * R);
        v.push_back(x); v.push_back(y); v.push_back(z);
      }
    }
  }
  for (int a = 0; a < rings - 1; a++)
    for (int b = 0; b < L; b++) {
      unsigned short i0 = (unsigned short)(a * (L + 1) + b), i1 = (unsigned short)(i0 + L + 1);
      unsigned short t[6] = {i0, i1, (unsigned short)(i0 + 1), (unsigned short)(i0 + 1), i1, (unsigned short)(i1 + 1)};
      for (int k = 0; k < 6; k++) idx.push_back(t[k]);
    }
  return makeMesh(v, idx);
}

// ---- small column-major matrix helpers ----
static void mul(float* o, const float* a, const float* b) {
  for (int c = 0; c < 4; c++)
    for (int r = 0; r < 4; r++) {
      float s = 0;
      for (int k = 0; k < 4; k++) s += a[k * 4 + r] * b[c * 4 + k];
      o[c * 4 + r] = s;
    }
}

static void persp(float* m, float fovy, float asp, float n, float f) {
  float t = 1.0f / tanf(fovy * 0.5f);
  for (int i = 0; i < 16; i++) m[i] = 0;
  m[0] = t / asp; m[5] = t;
  m[10] = (f + n) / (n - f); m[11] = -1; m[14] = 2 * f * n / (n - f);
}

static void ortho(float* m, float e, float n, float f) {
  for (int i = 0; i < 16; i++) m[i] = 0;
  m[0] = 1.f / e; m[5] = 1.f / e; m[10] = -2.f / (f - n);
  m[14] = -(f + n) / (f - n); m[15] = 1;
}

static void viewM(float* m, const float* r, const float* u, const float* f, const float* e) {
  m[0] = r[0]; m[4] = r[1]; m[8] = r[2];   m[12] = -(r[0] * e[0] + r[1] * e[1] + r[2] * e[2]);
  m[1] = u[0]; m[5] = u[1]; m[9] = u[2];   m[13] = -(u[0] * e[0] + u[1] * e[1] + u[2] * e[2]);
  m[2] = -f[0]; m[6] = -f[1]; m[10] = -f[2]; m[14] = f[0] * e[0] + f[1] * e[1] + f[2] * e[2];
  m[3] = m[7] = m[11] = 0; m[15] = 1;
}

static void modelM(float* m, float tx, float ty, float tz, float sx, float sy, float sz) {
  for (int i = 0; i < 16; i++) m[i] = 0;
  m[0] = sx; m[5] = sy; m[10] = sz; m[15] = 1;
  m[12] = tx; m[13] = ty; m[14] = tz;
}

static void modelRY(float* m, float tx, float ty, float tz, float sx, float sy, float sz, float yaw) {
  float c = cosf(yaw), s = sinf(yaw);
  for (int i = 0; i < 16; i++) m[i] = 0;
  m[0] = c * sx; m[2] = -s * sx; m[5] = sy; m[8] = s * sz; m[10] = c * sz;
  m[12] = tx; m[13] = ty; m[14] = tz; m[15] = 1;
}

static void cross3(float* o, const float* a, const float* b) {
  o[0] = a[1] * b[2] - a[2] * b[1];
  o[1] = a[2] * b[0] - a[0] * b[2];
  o[2] = a[0] * b[1] - a[1] * b[0];
}

static void norm3(float* a) {
  float l = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
  if (l > 0) { a[0] /= l; a[1] /= l; a[2] /= l; }
}

// ---- GPU targets ----
void Renderer::ensureScene(int w, int h) {
  if (sceneFbo && w == fbW && h == fbH) return;
  if (sceneFbo) {
    glDeleteFramebuffers(1, &sceneFbo);
    glDeleteTextures(1, &sceneTex);
    glDeleteRenderbuffers(1, &sceneDepth);
  }
  fbW = w; fbH = h;
  glGenTextures(1, &sceneTex);
  glBindTexture(GL_TEXTURE_2D, sceneTex);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glGenRenderbuffers(1, &sceneDepth);
  glBindRenderbuffer(GL_RENDERBUFFER, sceneDepth);
  glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
  glGenFramebuffers(1, &sceneFbo);
  glBindFramebuffer(GL_FRAMEBUFFER, sceneFbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, sceneTex, 0);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, sceneDepth);
  if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) LOGE("scene fbo incomplete");
}

void Renderer::ensureShadow(int size) {
  if (size == shadowSize) return;
  if (shadowFbo) {
    glDeleteFramebuffers(1, &shadowFbo);
    glDeleteTextures(1, &shadowTex);
    shadowFbo = shadowTex = 0;
  }
  shadowSize = size;
  if (size == 0) return;
  glGenTextures(1, &shadowTex);
  glBindTexture(GL_TEXTURE_2D, shadowTex);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, size, size, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
  glGenFramebuffers(1, &shadowFbo);
  glBindFramebuffer(GL_FRAMEBUFFER, shadowFbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, shadowTex, 0);
  const GLenum none = GL_NONE;
  glDrawBuffers(1, &none);
  glReadBuffer(GL_NONE);
  if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) LOGE("shadow fbo incomplete");
}

static Mesh makeMeshGlb(const MeshData& md) {
  Mesh m;
  glGenVertexArrays(1, &m.vao);
  glBindVertexArray(m.vao);
  glGenBuffers(1, &m.vbo);
  glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
  glBufferData(GL_ARRAY_BUFFER, md.verts.size() * sizeof(float), md.verts.data(), GL_STATIC_DRAW);
  glGenBuffers(1, &m.ibo);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ibo);
  glBufferData(GL_ELEMENT_ARRAY_BUFFER, md.idxs.size() * sizeof(uint32_t), md.idxs.data(), GL_STATIC_DRAW);
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 36, (void*)0);
  glEnableVertexAttribArray(1);
  glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 36, (void*)12);
  glEnableVertexAttribArray(2);
  glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, 36, (void*)24);
  m.count = (int)md.idxs.size();
  m.idx32 = true;
  glBindVertexArray(0);
  return m;
}

void Renderer::clearModels() {
  for (auto& kv : modelCache) {
    if (kv.second.vao) glDeleteVertexArrays(1, &kv.second.vao);
    if (kv.second.vbo) glDeleteBuffers(1, &kv.second.vbo);
    if (kv.second.ibo) glDeleteBuffers(1, &kv.second.ibo);
  }
  modelCache.clear();
  modelFailed.clear();
}

void Renderer::setModelsDir(const std::string& dir) {
  if (dir == modelsDir) return;
  clearModels();
  modelsDir = dir;
}

const Mesh* Renderer::modelMesh(const std::string& name) {
  auto it = modelCache.find(name);
  if (it != modelCache.end()) return &it->second;
  if (modelFailed.count(name) || modelsDir.empty()) return nullptr;
  MeshData md;
  std::string err;
  if (!loadGlb(modelsDir + "/" + name, md, err)) {
    LOGE("glb %s: %s", name.c_str(), err.c_str());
    modelFailed[name] = true;
    return nullptr;
  }
  modelCache[name] = makeMeshGlb(md);
  return &modelCache[name];
}

bool Renderer::init() {
  // (re)create everything: old GL handles died with the old context
  sceneFbo = sceneTex = sceneDepth = 0; fbW = fbH = 0;
  shadowFbo = shadowTex = 0; shadowSize = 0;
  modelCache.clear();
  modelFailed.clear();
  objProg = linkProgram(OBJ_VS, OBJ_FS);
  skyProg = linkProgram(SKY_VS, SKY_FS);
  depthProg = linkProgram(DEPTH_VS, DEPTH_FS);
  presentProg = linkProgram(PRESENT_VS, PRESENT_FS);
  gizmoProg = linkProgram(GIZ_VS, GIZ_FS);
  if (!objProg || !skyProg || !depthProg || !presentProg || !gizmoProg) return false;
  cube = makeCube();
  sphere = makeSphere();
  capsule = makeCapsule();
  return true;
}

void Renderer::draw(const Scene& sc, const Camera& cam, int w, int h, const float* vr, const Settings& st, const PlayerPose& pose, const GizmoView& gz) {
  const float PI = 3.14159265f;
  const Quality q = qualityInfo(st.quality);
  const float vw = std::max(1.f, vr[2]), vh = std::max(1.f, vr[3]);   // size of the Scene view
  int rw = std::max(1, (int)(vw * q.scale)), rh = std::max(1, (int)(vh * q.scale));
  ensureScene(rw, rh);
  ensureShadow(q.shadowSize);
  const bool useSh = q.shadowSize > 0 && shadowFbo != 0;

  auto U = [](unsigned p, const char* n) { return glGetUniformLocation(p, n); };
  auto meshFor = [&](const Obj& o) -> const Mesh& {
    if (o.type == "sphere") return sphere;
    if (o.type.compare(0, 4, "glb:") == 0) {
      if (const Mesh* gm = modelMesh(o.type.substr(4))) return *gm;
    }
    return cube;
  };

  // sun direction
  float elv = std::min(85.f, std::max(2.f, st.sunElev));
  float el = elv * PI / 180, az = st.sunAz * PI / 180;
  float sd[3] = {cosf(el) * sinf(az), sinf(el), cosf(el) * cosf(az)};
  float strength = st.sunStr * std::min(1.f, elv / 8.f);

  // camera basis
  float cy = cosf(cam.yaw), sy = sinf(cam.yaw), cp = cosf(cam.pitch), sp = sinf(cam.pitch);
  float f[3] = {-sy * cp, sp, -cy * cp};
  float r[3] = {cy, 0, -sy};
  float u[3];
  cross3(u, r, f);
  float e[3] = {cam.x, cam.y, cam.z};
  float fov = 60 * PI / 180, asp = vw / vh, tanH = tanf(fov * 0.5f);

  float P[16], V[16], VP[16], M[16], LVP[16];
  persp(P, fov, asp, 0.1f, 500.f);
  viewM(V, r, u, f, e);
  mul(VP, P, V);

  // everything that gets drawn: scene objects + the player capsule
  struct Item { const Mesh* m; float M[16]; float col[3]; };
  std::vector<Item> items;
  for (const Obj& o : sc.objs) {
    if (!o.active()) continue;
    Item it;
    it.m = &meshFor(o);
    modelRY(it.M, o.pos[0], o.pos[1] + o.scl[1] * 0.5f, o.pos[2], o.scl[0], o.scl[1], o.scl[2], o.rot * PI / 180.f);
    for (int i = 0; i < 3; i++) it.col[i] = o.col[i];
    items.push_back(it);
  }
  if (pose.visible) {
    Item body;
    float vz = 0.27f, vy = 1.4f;  // where the visor sits for each model
    if (sc.player.model == 1) {         // block
      body.m = &cube;
      modelRY(body.M, pose.x, pose.y + 0.9f, pose.z, 0.7f, 1.8f, 0.5f, pose.yaw);
      vz = 0.25f; vy = 1.45f;
    } else if (sc.player.model == 2) {  // egg
      body.m = &sphere;
      modelRY(body.M, pose.x, pose.y + 0.9f, pose.z, 1.0f, 1.8f, 1.0f, pose.yaw);
      vz = 0.38f; vy = 1.4f;
    } else {                            // capsule
      body.m = &capsule;
      modelRY(body.M, pose.x, pose.y, pose.z, 1, 1, 1, pose.yaw);
    }
    for (int i = 0; i < 3; i++) body.col[i] = sc.player.col[i];
    items.push_back(body);
    Item visor;  // dark strip so you can see which way it faces
    visor.m = &cube;
    modelRY(visor.M, pose.x - vz * sinf(pose.yaw), pose.y + vy, pose.z - vz * cosf(pose.yaw),
            0.34f, 0.14f, 0.12f, pose.yaw);
    visor.col[0] = 0.08f; visor.col[1] = 0.08f; visor.col[2] = 0.1f;
    items.push_back(visor);
  }

  // ---- 1) shadow pass (sun's point of view, follows the camera) ----
  if (useSh) {
    float lf[3] = {-sd[0], -sd[1], -sd[2]};
    float up[3] = {0, 1, 0}, lr[3], lu[3];
    cross3(lr, lf, up); norm3(lr);
    cross3(lu, lr, lf);
    float lp[3] = {cam.x + sd[0] * 60, sd[1] * 60, cam.z + sd[2] * 60};
    float LV[16], LP[16];
    viewM(LV, lr, lu, lf, lp);
    ortho(LP, 24.f, 1.f, 120.f);
    mul(LVP, LP, LV);

    glBindTexture(GL_TEXTURE_2D, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFbo);
    glViewport(0, 0, shadowSize, shadowSize);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(2.f, 4.f);
    glUseProgram(depthProg);
    glUniformMatrix4fv(U(depthProg, "uLVP"), 1, GL_FALSE, LVP);
    GLint dM = U(depthProg, "uM");
    for (const Item& it : items) {
      glUniformMatrix4fv(dM, 1, GL_FALSE, it.M);
      glBindVertexArray(it.m->vao);
      glDrawElements(GL_TRIANGLES, it.m->count, it.m->idx32 ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT, 0);
    }
    glDisable(GL_POLYGON_OFFSET_FILL);
  }

  // ---- 2) main pass into the (scaled) scene texture ----
  glBindFramebuffer(GL_FRAMEBUFFER, sceneFbo);
  glViewport(0, 0, rw, rh);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

  glDisable(GL_DEPTH_TEST);
  glUseProgram(skyProg);
  glUniform3fv(U(skyProg, "uR"), 1, r);
  glUniform3fv(U(skyProg, "uU"), 1, u);
  glUniform3fv(U(skyProg, "uF"), 1, f);
  glUniform2f(U(skyProg, "uT"), tanH * asp, tanH);
  glUniform3fv(U(skyProg, "uSun"), 1, sd);
  glUniform1f(U(skyProg, "uBright"), st.bright);
  glBindVertexArray(0);
  glDrawArrays(GL_TRIANGLES, 0, 3);

  glEnable(GL_DEPTH_TEST);
  glUseProgram(objProg);
  glUniformMatrix4fv(U(objProg, "uVP"), 1, GL_FALSE, VP);
  glUniform3fv(U(objProg, "uSun"), 1, sd);
  glUniform3fv(U(objProg, "uCam"), 1, e);
  glUniform3f(U(objProg, "uSky"), 0.62f, 0.75f, 0.90f);
  glUniform1f(U(objProg, "uStr"), strength);
  glUniform1f(U(objProg, "uBright"), st.bright);
  glUniform1i(U(objProg, "uSpec"), q.spec);
  glUniform1i(U(objProg, "uSh"), useSh ? 1 : 0);
  glUniform1i(U(objProg, "uPcf"), q.pcf);
  glUniform1f(U(objProg, "uTexel"), useSh ? 1.0f / (float)shadowSize : 0.f);
  if (useSh) glUniformMatrix4fv(U(objProg, "uLVP"), 1, GL_FALSE, LVP);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, useSh ? shadowTex : 0);
  glUniform1i(U(objProg, "uShadow"), 0);

  GLint oM = U(objProg, "uM"), oC = U(objProg, "uCol");
  glVertexAttrib3f(2, 1.f, 1.f, 1.f);  // default white color for meshes without vertex colors
  if (sc.showGround) {
    // ground follows the camera
    modelM(M, cam.x, -0.1f, cam.z, 400, 0.2f, 400);
    glUniformMatrix4fv(oM, 1, GL_FALSE, M);
    glUniform3f(oC, 0.42f, 0.56f, 0.37f);
    glBindVertexArray(cube.vao);
    glDrawElements(GL_TRIANGLES, cube.count, GL_UNSIGNED_SHORT, 0);
  }

  for (const Item& it : items) {
    glUniformMatrix4fv(oM, 1, GL_FALSE, it.M);
    glUniform3fv(oC, 1, it.col);
    glBindVertexArray(it.m->vao);
    glDrawElements(GL_TRIANGLES, it.m->count, it.m->idx32 ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT, 0);
  }

  // ---- editor gizmo: outline + arrows, drawn on top of everything ----
  if (gz.on) {
    glDisable(GL_DEPTH_TEST);
    glUseProgram(gizmoProg);
    glUniformMatrix4fv(U(gizmoProg, "uVP"), 1, GL_FALSE, VP);
    GLint gM = U(gizmoProg, "uM"), gC = U(gizmoProg, "uCol");
    glBindVertexArray(cube.vao);
    auto box = [&](float cx, float cy2, float cz, float sx, float sy2, float sz, const float* col) {
      float Mm[16];
      modelRY(Mm, cx, cy2, cz, sx, sy2, sz, 0);
      glUniformMatrix4fv(gM, 1, GL_FALSE, Mm);
      glUniform3fv(gC, 1, col);
      glDrawElements(GL_TRIANGLES, cube.count, GL_UNSIGNED_SHORT, 0);
    };
    const float YEL[3] = {1.f, 0.9f, 0.2f};
    const float AXC[3][3] = {{0.95f, 0.2f, 0.2f}, {0.3f, 0.9f, 0.3f}, {0.25f, 0.45f, 1.f}};
    float dx = gz.pos[0] - cam.x, dy = gz.pos[1] - cam.y, dz = gz.pos[2] - cam.z;
    float dist = sqrtf(dx * dx + dy * dy + dz * dz);

    // yellow outline around the selected block
    float hx = gz.scl[0] / 2, hy = gz.scl[1] / 2, hz = gz.scl[2] / 2, t = std::max(0.02f, 0.006f * dist);
    for (int a = -1; a <= 1; a += 2)
      for (int b = -1; b <= 1; b += 2) {
        box(gz.pos[0], gz.pos[1] + a * hy, gz.pos[2] + b * hz, gz.scl[0], t, t, YEL);
        box(gz.pos[0] + a * hx, gz.pos[1], gz.pos[2] + b * hz, t, gz.scl[1], t, YEL);
        box(gz.pos[0] + a * hx, gz.pos[1] + b * hy, gz.pos[2], t, t, gz.scl[2], YEL);
      }

    // arrows: red X, green Y, blue Z
    float L, th;
    gizmoSize(cam, gz.pos, &L, &th);
    float wd = L * 0.045f, tip = L * (gz.tool == 1 ? 0.2f : 0.13f);
    for (int a = 0; a < 3; a++) {
      const float* col = (gz.active == a) ? YEL : AXC[a];
      float sc3[3] = {wd, wd, wd};
      sc3[a] = L;
      float cen[3] = {gz.pos[0], gz.pos[1], gz.pos[2]};
      cen[a] += L / 2;
      box(cen[0], cen[1], cen[2], sc3[0], sc3[1], sc3[2], col);
      float tp[3] = {gz.pos[0], gz.pos[1], gz.pos[2]};
      tp[a] += L;
      box(tp[0], tp[1], tp[2], tip, tip, tip, col);
    }
    glEnable(GL_DEPTH_TEST);
  }

  // ---- 3) put the scene texture on the screen ----
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glViewport(0, 0, w, h);
  glClearColor(0.157f, 0.157f, 0.157f, 1.f);
  glClear(GL_COLOR_BUFFER_BIT);
  glViewport((int)vr[0], h - (int)(vr[1] + vh), (int)vw, (int)vh);   // GL counts y from the bottom
  glDisable(GL_DEPTH_TEST);
  glUseProgram(presentProg);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, sceneTex);
  glUniform1i(U(presentProg, "uTex"), 0);
  glBindVertexArray(0);
  glDrawArrays(GL_TRIANGLES, 0, 3);
}
