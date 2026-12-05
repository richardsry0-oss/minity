#include "engine.h"
#include <GLES3/gl3.h>
#include <android/log.h>
#include <cmath>
#include <vector>

#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "minity", __VA_ARGS__)

static const char* OBJ_VS = R"(#version 300 es
layout(location=0) in vec3 aP;
layout(location=1) in vec3 aN;
uniform mat4 uVP;
uniform mat4 uM;
out vec3 vN;
out vec3 vW;
void main() {
  vec4 w = uM * vec4(aP, 1.0);
  vW = w.xyz;
  vN = mat3(uM) * aN;
  gl_Position = uVP * w;
}
)";

static const char* OBJ_FS = R"(#version 300 es
precision highp float;
in vec3 vN;
in vec3 vW;
uniform vec3 uCol;
uniform vec3 uSun;
uniform vec3 uCam;
uniform vec3 uSky;
out vec4 o;
void main() {
  vec3 n = normalize(vN);
  vec3 albedo = pow(uCol, vec3(2.2));
  float d = max(dot(n, uSun), 0.0);
  vec3 amb = mix(vec3(0.05, 0.05, 0.04), vec3(0.14, 0.2, 0.34), n.y * 0.5 + 0.5);
  vec3 v = normalize(uCam - vW);
  vec3 h = normalize(uSun + v);
  float sp = pow(max(dot(n, h), 0.0), 48.0) * 0.25;
  vec3 c = albedo * (amb + d * vec3(1.0, 0.95, 0.82) * 1.3) + sp * d;
  c = pow(c, vec3(1.0 / 2.2));
  float f = clamp((length(uCam - vW) - 25.0) / 125.0, 0.0, 1.0);
  o = vec4(mix(c, uSky, f), 1.0);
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
  o = vec4(c, 1.0);
}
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

static GLuint link(const char* vs, const char* fs) {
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

// column-major 4x4 helpers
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

bool Renderer::init() {
  objProg = link(OBJ_VS, OBJ_FS);
  skyProg = link(SKY_VS, SKY_FS);
  if (!objProg || !skyProg) return false;
  uVP = glGetUniformLocation(objProg, "uVP");
  uM = glGetUniformLocation(objProg, "uM");
  uCol = glGetUniformLocation(objProg, "uCol");
  uSun = glGetUniformLocation(objProg, "uSun");
  uCam = glGetUniformLocation(objProg, "uCam");
  uSky = glGetUniformLocation(objProg, "uSky");
  sR = glGetUniformLocation(skyProg, "uR");
  sU = glGetUniformLocation(skyProg, "uU");
  sF = glGetUniformLocation(skyProg, "uF");
  sT = glGetUniformLocation(skyProg, "uT");
  sSun = glGetUniformLocation(skyProg, "uSun");
  cube = makeCube();
  sphere = makeSphere();
  return true;
}

void Renderer::draw(const Scene& sc, const Camera& cam, int w, int h) {
  const float PI = 3.14159265f;
  glViewport(0, 0, w, h);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

  float el = sc.sunElev * PI / 180, az = sc.sunAz * PI / 180;
  float sd[3] = {cosf(el) * sinf(az), sinf(el), cosf(el) * cosf(az)};

  float cy = cosf(cam.yaw), sy = sinf(cam.yaw), cp = cosf(cam.pitch), sp = sinf(cam.pitch);
  float f[3] = {-sy * cp, sp, -cy * cp};
  float r[3] = {cy, 0, -sy};
  float u[3] = {r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0]};
  float e[3] = {cam.x, cam.y, cam.z};

  float fov = 60 * PI / 180, asp = (float)w / (float)h, tanH = tanf(fov * 0.5f);

  // sky + sun
  glDisable(GL_DEPTH_TEST);
  glUseProgram(skyProg);
  glUniform3fv(sR, 1, r);
  glUniform3fv(sU, 1, u);
  glUniform3fv(sF, 1, f);
  glUniform2f(sT, tanH * asp, tanH);
  glUniform3fv(sSun, 1, sd);
  glBindVertexArray(0);
  glDrawArrays(GL_TRIANGLES, 0, 3);

  // objects
  glEnable(GL_DEPTH_TEST);
  float P[16], V[16], VP[16], M[16];
  persp(P, fov, asp, 0.1f, 500.f);
  viewM(V, r, u, f, e);
  mul(VP, P, V);

  glUseProgram(objProg);
  glUniformMatrix4fv(uVP, 1, GL_FALSE, VP);
  glUniform3fv(uSun, 1, sd);
  glUniform3fv(uCam, 1, e);
  glUniform3f(uSky, 0.62f, 0.75f, 0.90f);

  // ground follows the camera
  modelM(M, cam.x, -0.1f, cam.z, 400, 0.2f, 400);
  glUniformMatrix4fv(uM, 1, GL_FALSE, M);
  glUniform3f(uCol, 0.42f, 0.56f, 0.37f);
  glBindVertexArray(cube.vao);
  glDrawElements(GL_TRIANGLES, cube.count, GL_UNSIGNED_SHORT, 0);

  for (const Obj& o : sc.objs) {
    const Mesh& m = (o.type == "sphere") ? sphere : cube;
    modelM(M, o.pos[0], o.pos[1] + o.scl[1] * 0.5f, o.pos[2], o.scl[0], o.scl[1], o.scl[2]);
    glUniformMatrix4fv(uM, 1, GL_FALSE, M);
    glUniform3fv(uCol, 1, o.col);
    glBindVertexArray(m.vao);
    glDrawElements(GL_TRIANGLES, m.count, GL_UNSIGNED_SHORT, 0);
  }
  glBindVertexArray(0);
}
