#include "engine.h"
#include <cmath>

// Player: a 0.3 radius, 1.8 tall body. cam.y is the eye, 1.6 above the feet.
// Boxes (cubes and spheres use their bounding box) block you from the side
// and you can land on top of them.
static const float EYE = 1.6f, RADIUS = 0.3f, BODY = 1.8f, STEP = 0.35f;
static const float GRAVITY = 20.f;

static bool blocked(const Scene& sc, float x, float z, float feet) {
  for (const Obj& o : sc.objs) {
    if (!o.active()) continue;
    float bottom = o.pos[1], top = o.pos[1] + o.scl[1];
    if (top <= feet + STEP) continue;   // low enough to step onto
    if (bottom >= feet + BODY) continue;  // above your head
    if (fabsf(x - o.pos[0]) < o.scl[0] * 0.5f + RADIUS &&
        fabsf(z - o.pos[2]) < o.scl[2] * 0.5f + RADIUS)
      return true;
  }
  return false;
}

void stepPlayer(Camera& cam, Player& p, const Scene& sc, float dx, float dz, float dt, bool jump, float jumpSpeed) {
  float feet = cam.y - EYE;

  // sideways: each axis on its own so you slide along walls
  cam.x += dx;
  if (blocked(sc, cam.x, cam.z, feet)) cam.x -= dx;
  cam.z += dz;
  if (blocked(sc, cam.x, cam.z, feet)) cam.z -= dz;

  // what are we standing on? (ground = 0 when shown, or the top of a box under us)
  float floorY = sc.showGround ? 0.f : -1e9f;
  for (const Obj& o : sc.objs) {
    if (!o.active()) continue;
    float top = o.pos[1] + o.scl[1];
    if (top > feet + STEP) continue;
    if (fabsf(cam.x - o.pos[0]) < o.scl[0] * 0.5f + RADIUS * 0.7f &&
        fabsf(cam.z - o.pos[2]) < o.scl[2] * 0.5f + RADIUS * 0.7f && top > floorY)
      floorY = top;
  }

  if (jump && p.ground) { p.vy = jumpSpeed; p.ground = false; }
  p.vy -= GRAVITY * dt;
  float nf = feet + p.vy * dt;
  if (nf <= floorY) {
    nf = floorY;
    if (p.vy < 0) p.vy = 0;
    p.ground = true;
  } else {
    p.ground = false;
  }
  if (!sc.showGround && nf < sc.player.spawn[1] - 25.f) {   // fell into the void: respawn
    cam.x = sc.player.spawn[0];
    cam.z = sc.player.spawn[2];
    nf = sc.player.spawn[1];
    p.vy = 0;
    p.ground = false;
  }
  cam.y = nf + EYE;
}
