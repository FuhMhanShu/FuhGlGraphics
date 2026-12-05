// head silhouette of the human skin SDF (rest pose): front (x-y) and side (z-y) occupancy
// usage: head_profile m|f  ->  "H <stature> <y0> <step>" then rows "front|side"
#include <fuhglgraphics/procedural/humangen.hpp>
#include <fuhglgraphics/procedural/creaturegen.hpp>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>
namespace pg = fuhglgraphics::procedural;
using V = fuhgl::math::Vec3;
int main(int argc, char** argv) {
  const bool male = argc > 1 && argv[1][0] == 'm';
  pg::HumanTraits t; t.sex = male ? pg::Sex::Male : pg::Sex::Female; t.ageYears = male ? 30.f : 28.f;
  auto bp = pg::deriveHumanBlueprint(t, male ? 5u : 11u); bp.hair = pg::HairStyle::Bald;
  if (argc > 2 && argv[2][0] == 'n') bp.anatomical = false; // body-only head
  auto sk = pg::buildHumanSkeleton(bp);
  auto an = pg::deriveHumanAnatomy(bp);
  int hd = -1;
  for (int i = 0; i < sk.jointCount(); ++i) if (sk.nodes[i].name == "head") hd = i;
  const V hc = sk.worldPos(hd);
  const float H = bp.stature, st = H / 1100.f;
  const float y0 = hc.y + 0.1f * H; // top row
  const int NX = static_cast<int>(0.22f * H / st), NZ = static_cast<int>(0.3f * H / st), NY = static_cast<int>(0.3f * H / st);
  std::printf("H %f %f %f\n", H, y0, st);
  std::vector<std::string> front(NY, std::string(NX, '.')), side(NY, std::string(NZ, '.'));
  std::vector<std::thread> th;
  for (int k = 0; k < 8; ++k) th.emplace_back([&, k] {
    for (int iy = k; iy < NY; iy += 8) {
      const float y = y0 - (iy + 0.5f) * st;
      for (int ix = 0; ix < NX; ++ix)
        for (int iz = 0; iz < NZ; ++iz) {
          const V p{-0.11f * H + (ix + 0.5f) * st, y, hc.z + 0.15f * H - (iz + 0.5f) * st}; // side: face left
          if (front[iy][ix] == '#' && side[iy][iz] == '#') continue;
          if (pg::anatomySdf(sk, an, p) < 0.f) { front[iy][ix] = '#'; side[iy][iz] = '#'; }
        }
    }
  });
  for (auto& x : th) x.join();
  for (int iy = 0; iy < NY; ++iy) std::printf("%s|%s\n", front[iy].c_str(), side[iy].c_str());
}
