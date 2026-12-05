// silhouette profile of the human skin SDF: front (x) and side (z) occupancy per height
#include <fuhglgraphics/procedural/humangen.hpp>
#include <fuhglgraphics/procedural/creaturegen.hpp>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <thread>
namespace pg = fuhglgraphics::procedural;
using V = fuhgl::math::Vec3;
int main(int argc, char** argv) {
  const bool male = argc > 1 && argv[1][0] == 'm';
  // arm angle from vertical (rad, absolute; the bind pose is the 40 deg A-pose)
  const float armT = argc > 2 ? std::atof(argv[2]) : 0.78f;
  const float legA = argc > 3 ? std::atof(argv[3]) : 0.07f; // extra stance per leg (rad)
  pg::HumanTraits t; t.sex = male ? pg::Sex::Male : pg::Sex::Female; t.ageYears = male ? 30.f : 28.f;
  auto bp = pg::deriveHumanBlueprint(t, male ? 5u : 11u); bp.hair = pg::HairStyle::Bald;
  auto rest = pg::buildHumanSkeleton(bp);
  std::vector<V> pose(rest.jointCount());
  for (int i = 0; i < rest.jointCount(); ++i) pose[i] = rest.worldPos(i);
  for (int i = 0; i < rest.jointCount(); ++i) {
    int sh = -1;
    for (int j = rest.nodes[i].parent; j >= 0; j = rest.nodes[j].parent)
      if (rest.nodes[j].name == "shoulderL" || rest.nodes[j].name == "shoulderR") { sh = j; break; }
    if (sh < 0) {
      // stance: legs ~4 deg apart around the hip joints (reference A-pose)
      int hp = -1;
      for (int j = i; j >= 0; j = rest.nodes[j].parent)
        if (rest.nodes[j].name == "hipL" || rest.nodes[j].name == "hipR") { hp = j; break; }
      if (hp < 0 || hp == i) continue;
      V c = rest.worldPos(hp), d = pose[i] - c; float a = (c.x > 0 ? 1 : -1) * legA;
      pose[i] = c + V{d.x * std::cos(a) - d.y * std::sin(a), d.x * std::sin(a) + d.y * std::cos(a), d.z};
      continue;
    }
    int el = -1;
    for (int j = 0; j < rest.jointCount(); ++j)
      if (rest.nodes[j].name == (rest.nodes[sh].name.back() == 'L' ? "elbowL" : "elbowR")) el = j;
    V c = rest.worldPos(sh), d = pose[i] - c, de = rest.worldPos(el) - c;
    const float sx = c.x > 0 ? 1.f : -1.f;
    float a = sx * (armT - std::atan2(sx * de.x, -de.y));
    pose[i] = c + V{d.x * std::cos(a) - d.y * std::sin(a), d.x * std::sin(a) + d.y * std::cos(a), d.z};
  }
  auto sk = pg::applyPose(rest, pose);
  auto an = pg::deriveHumanAnatomy(bp);
  const float H = bp.stature, st = 0.004f;
  const int NX = static_cast<int>(1.4f * H / st), NZ = static_cast<int>(0.5f * H / st), NY = 200;
  // top / bottom
  std::printf("H %f\n", H);
  std::vector<std::string> front(NY, std::string(NX, '.')), side(NY, std::string(NZ, '.'));
  std::vector<std::thread> th;
  for (int k = 0; k < 8; ++k) th.emplace_back([&, k] {
    for (int iy = k; iy < NY; iy += 8) {
      const float y = H * 1.02f * (1.f - (iy + 0.5f) / NY);
      for (int ix = 0; ix < NX; ++ix)
        for (int iz = 0; iz < NZ; ++iz) {
          const V p{-0.7f * H + (ix + 0.5f) * st, y, -0.25f * H + (iz + 0.5f) * st};
          if (front[iy][ix] == '#' && side[iy][iz] == '#') continue;
          if (pg::anatomySdf(sk, an, p) < 0.f) { front[iy][ix] = '#'; side[iy][iz] = '#'; }
        }
    }
  });
  for (auto& x : th) x.join();
  for (int iy = 0; iy < NY; ++iy) std::printf("%s|%s\n", front[iy].c_str(), side[iy].c_str());
}
