#pragma once
#include <string>
#include <vector>
#include <android/asset_manager.h>

struct Obj {
  std::string name, type;
  float pos[3] = {0, 0, 0};
  float scl[3] = {1, 1, 1};
  float col[3] = {0.8f, 0.8f, 0.8f};
};

struct Scene {
  std::vector<Obj> objs;
  float sunElev = 30, sunAz = 160;
};

struct Camera { float x = 0, y = 1.6f, z = 6, yaw = 0, pitch = 0; };

// scene.cpp: reads game.txt (make / move / scale / color / sun)
bool loadScene(AAssetManager* am, const char* file, Scene& out);

struct Mesh { unsigned vao = 0, vbo = 0, ibo = 0; int count = 0; };

// renderer.cpp: OpenGL ES 3 drawing
struct Renderer {
  bool init();
  void draw(const Scene& sc, const Camera& cam, int w, int h);
  unsigned objProg = 0, skyProg = 0;
  Mesh cube, sphere;
  int uVP = -1, uM = -1, uCol = -1, uSun = -1, uCam = -1, uSky = -1;
  int sR = -1, sU = -1, sF = -1, sT = -1, sSun = -1;
};
