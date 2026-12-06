// Voxelizes the human body (skin SDF) in the frame of the "Koerper_Bauanleitung" sheet:
// A-pose (arms 40 deg from vertical), scaled to the sheet stature, 1 cm voxels.
// Grid: x [-0.60, 0.60), y [0, 1.84), z [-0.30, 0.30) -> 120 x 184 x 60, x fastest, then z, then y.
// Usage: voxel_body m|f out.bin [key=value ...]   |   voxel_body m|f - print (blueprint values)
//   keys override blueprint fields (metres): chestWidth chestDepth waistWidth waistDepth hipWidth
//   hipDepth shoulderWidth upperArmR forearmR wristR thighR kneeR ankleR neckR muscle fat
// Output: raw bytes (0/1), one per voxel.
#include <fuhglgraphics/procedural/humangen.hpp>
#include <fuhglgraphics/procedural/creaturegen.hpp>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
namespace pg = fuhglgraphics::procedural;
using V = fuhgl::math::Vec3;
static int findJoint(const pg::Skeleton& s, const std::string& nm) {
    for (int i = 0; i < s.jointCount(); ++i)
        if (s.nodes[static_cast<std::size_t>(i)].name == nm) return i;
    return -1;
}
int main(int argc, char** argv) {
    if (argc < 3) { std::fprintf(stderr, "usage: voxel_body m|f out.bin [key=value ...]\n"); return 1; }
    const bool male = argv[1][0] == 'm';
    pg::HumanTraits t;
    t.sex = male ? pg::Sex::Male : pg::Sex::Female;
    t.ageYears = male ? 30.f : 28.f;
    auto bp = pg::deriveHumanBlueprint(t, male ? 5u : 11u);
    bp.hair = pg::HairStyle::Bald;
    for (int a = 3; a < argc; ++a) {
        const char* eq = std::strchr(argv[a], '=');
        if (!eq) continue;
        const std::string k(argv[a], static_cast<std::size_t>(eq - argv[a]));
        const float v = static_cast<float>(std::atof(eq + 1));
        float* f = k == "chestWidth" ? &bp.chestWidth : k == "chestDepth" ? &bp.chestDepth
                 : k == "waistWidth" ? &bp.waistWidth : k == "waistDepth" ? &bp.waistDepth
                 : k == "hipWidth" ? &bp.hipWidth : k == "hipDepth" ? &bp.hipDepth
                 : k == "shoulderWidth" ? &bp.shoulderWidth : k == "upperArmR" ? &bp.upperArmR
                 : k == "forearmR" ? &bp.forearmR : k == "wristR" ? &bp.wristR
                 : k == "thighR" ? &bp.thighR : k == "kneeR" ? &bp.kneeR : k == "ankleR" ? &bp.ankleR
                 : k == "neckR" ? &bp.neckR : k == "muscle" ? &bp.muscle : k == "fat" ? &bp.fat : nullptr;
        if (f) *f = v; else std::fprintf(stderr, "unknown key %s\n", k.c_str());
    }
    if (argc > 3 && std::string(argv[3]) == "print") { // blueprint values (for voxel_fit.py)
        std::printf("chestWidth %f\nchestDepth %f\nwaistWidth %f\nwaistDepth %f\nhipWidth %f\nhipDepth %f\n"
                    "shoulderWidth %f\nupperArmR %f\nforearmR %f\nwristR %f\nthighR %f\nkneeR %f\nankleR %f\n"
                    "neckR %f\nmuscle %f\nfat %f\nstature %f\n",
                    bp.chestWidth, bp.chestDepth, bp.waistWidth, bp.waistDepth, bp.hipWidth, bp.hipDepth,
                    bp.shoulderWidth, bp.upperArmR, bp.forearmR, bp.wristR, bp.thighR, bp.kneeR, bp.ankleR,
                    bp.neckR, bp.muscle, bp.fat, bp.stature);
        return 0;
    }
    auto rest = pg::buildHumanSkeleton(bp);
    const int n = rest.jointCount();
    std::vector<V> pose(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) pose[i] = rest.worldPos(i);
    for (const char* sn : {"shoulderL", "shoulderR"}) { // arms to the sheet's 40 deg
        const int sh = findJoint(rest, sn), el = findJoint(rest, sn[8] == 'L' ? "elbowL" : "elbowR");
        const V c = pose[sh], d0 = pose[el] - c;
        const float sx = c.x > 0 ? 1.f : -1.f;
        const float a = sx * (0.698f - std::atan2(sx * d0.x, -d0.y));
        for (int i = 0; i < n; ++i) {
            bool under = false;
            for (int j = rest.nodes[i].parent; j >= 0; j = rest.nodes[j].parent)
                if (j == sh) { under = true; break; }
            if (!under) continue;
            const V d = pose[i] - c;
            pose[i] = c + V{d.x * std::cos(a) - d.y * std::sin(a), d.x * std::sin(a) + d.y * std::cos(a), d.z};
        }
    }
    const auto sk = pg::applyPose(rest, pose);
    const auto an = pg::deriveHumanAnatomy(bp);
    const pg::AnatomyField field(sk, an);
    const float k = (male ? 1.795f : 1.675f) / bp.stature; // ours -> sheet
    constexpr int NX = 120, NY = 184, NZ = 60, B = 4;       // B: coarse block (voxels)
    constexpr float VS = 0.01f, X0 = -0.6f, Y0 = 0.f, Z0 = -0.3f;
    std::vector<unsigned char> occ(static_cast<std::size_t>(NX) * NY * NZ, 0);
    const auto at = [&](int x, int y, int z) -> unsigned char& { return occ[(static_cast<std::size_t>(y) * NZ + z) * NX + x]; };
    const auto sdf = [&](float xs, float ys, float zs) { return field(V{xs / k, ys / k, zs / k}) * k; };
    const unsigned nt = std::max(1u, std::thread::hardware_concurrency());
    std::vector<std::thread> th;
    for (unsigned ti = 0; ti < nt; ++ti)
        th.emplace_back([&, ti] {
            for (int by = static_cast<int>(ti) * B; by < NY; by += static_cast<int>(nt) * B)
                for (int bz = 0; bz < NZ; bz += B)
                    for (int bx = 0; bx < NX; bx += B) {
                        // block centre: far from the surface -> fill the whole block
                        const float c = sdf(X0 + (bx + 0.5f * B) * VS, Y0 + (by + 0.5f * B) * VS, Z0 + (bz + 0.5f * B) * VS);
                        if (std::fabs(c) > 0.9f * B * VS) {
                            if (c < 0.f)
                                for (int y = by; y < std::min(NY, by + B); ++y)
                                    for (int z = bz; z < std::min(NZ, bz + B); ++z)
                                        for (int x = bx; x < std::min(NX, bx + B); ++x) at(x, y, z) = 1;
                            continue;
                        }
                        for (int y = by; y < std::min(NY, by + B); ++y)
                            for (int z = bz; z < std::min(NZ, bz + B); ++z)
                                for (int x = bx; x < std::min(NX, bx + B); ++x)
                                    at(x, y, z) = sdf(X0 + (x + 0.5f) * VS, Y0 + (y + 0.5f) * VS, Z0 + (z + 0.5f) * VS) < 0.f;
                    }
        });
    for (auto& t2 : th) t2.join();
    FILE* f = std::fopen(argv[2], "wb");
    if (!f) return 1;
    std::fwrite(occ.data(), 1, occ.size(), f);
    std::fclose(f);
    return 0;
}
