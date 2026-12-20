#include "tool_catalog_internal.hpp"

#include "fuhglgraphics/world/simulation.hpp"
#include "fuhglgraphics/math/deterministic.hpp"
#include "fuhglgraphics/procedural/building_materials.hpp"
#include "fuhglgraphics/procedural/creature.hpp"
#include "fuhglgraphics/procedural/creature_rig.hpp"
#include "fuhglgraphics/procedural/creaturegen.hpp"
#include "fuhglgraphics/procedural/hairgen.hpp"
#include "fuhglgraphics/procedural/humangen.hpp"
#include "fuhglgraphics/procedural/lsystem.hpp"
#include "fuhglgraphics/procedural/marching_cubes.hpp"
#include "fuhglgraphics/procedural/noise.hpp"
#include "fuhglgraphics/procedural/sdf.hpp"
#include "fuhglgraphics/procedural/spawn.hpp"
#include "fuhglgraphics/procedural/terrain_palette.hpp"
#include "fuhglgraphics/procedural/voronoi.hpp"
#include "fuhglgraphics/procedural/wfc.hpp"
#include "fuhglgraphics/procedural/worldgen.hpp"
#include "fuhglgraphics/procedural/worldgen_json.hpp"

#include <algorithm>
#include <cmath>
#include <functional>

namespace fuhglgraphics::mcp {
namespace tc {

/// @brief Terrain grid MeshData from a GeneratedWorld heightmap (world-centered, y up, per-vertex normals
/// from the height gradient, per-vertex natural ground colour from the splatmap + climate, see
/// procedural/terrain_palette.hpp).
MeshData terrainMeshData(const procedural::GeneratedWorld& w) {
    MeshData md;
    const int gw = w.gridW, gh = w.gridH;
    if (gw < 2 || gh < 2 || static_cast<int>(w.heightmap.size()) != gw * gh) return md;
    md.vertices.reserve(static_cast<std::size_t>(gw) * gh * MeshData::kFloatsPerVertex);
    for (int z = 0; z < gh; ++z) {
        for (int x = 0; x < gw; ++x) {
            const float wx = -w.sizeX * 0.5f + w.sizeX * x / (gw - 1);
            const float wz = -w.sizeZ * 0.5f + w.sizeZ * z / (gh - 1);
            const float h = w.heightmap[static_cast<std::size_t>(x) + gw * z] * w.heightScale;
            const Vec3 c = procedural::terrainAlbedoAt(w, x, z);
            // normal from central differences of the height field (world units), so slopes are lit as slopes
            const auto hAt = [&](int xx, int zz) {
                xx = std::clamp(xx, 0, gw - 1);
                zz = std::clamp(zz, 0, gh - 1);
                return w.heightmap[static_cast<std::size_t>(xx) + static_cast<std::size_t>(gw) * zz] * w.heightScale;
            };
            const float dx = w.sizeX / (gw - 1), dz = w.sizeZ / (gh - 1);
            const float gx = (hAt(x + 1, z) - hAt(x - 1, z)) / (2.f * dx), gz = (hAt(x, z + 1) - hAt(x, z - 1)) / (2.f * dz);
            const float il = 1.f / std::sqrt(gx * gx + 1.f + gz * gz);
            const float v[11] = {wx, h, wz, -gx * il, il, -gz * il, c.x, c.y, c.z,
                                 x / static_cast<float>(gw - 1), z / static_cast<float>(gh - 1)};
            for (float f : v) md.vertices.push_back(f);
        }
    }
    for (int z = 0; z < gh - 1; ++z) {
        for (int x = 0; x < gw - 1; ++x) {
            const unsigned int a = static_cast<unsigned int>(x + gw * z);
            const unsigned int b = a + 1, c = a + gw, d = c + 1;
            const unsigned int t[6] = {a, c, b, b, c, d};
            md.indices.insert(md.indices.end(), std::begin(t), std::end(t));
        }
    }
    return md;
}

io::Json tProceduralNoise(const io::Json& a, ToolHost& /*host*/, std::string* err) {
    const unsigned seed = static_cast<unsigned>(argInt(a, "seed", 0));
    const std::string kind = argStr(a, "kind", "simplex3");
    const float scale = clampFloat(static_cast<float>(argNum(a, "scale", 1.0)), 1e-4f, 1e4f);
    const int octaves = clampInt(argInt(a, "octaves", 4), 1, 8);
    const float lacunarity = clampFloat(static_cast<float>(argNum(a, "lacunarity", 2.0)), 0.5f, 8.f);
    const float gain = clampFloat(static_cast<float>(argNum(a, "gain", 0.5)), 0.f, 1.f);
    const procedural::Noise noise(seed);
    const procedural::Noise::Base base = [&] {
        const std::string b = argStr(a, "base", "perlin");
        if (b == "value") return procedural::Noise::Base::Value;
        if (b == "simplex") return procedural::Noise::Base::Simplex;
        return procedural::Noise::Base::Perlin;
    }();
    std::vector<io::Json> values;
    auto evalOne = [&](double x, double y, double z) -> bool {
        const float fx = static_cast<float>(x) * scale, fy = static_cast<float>(y) * scale,
                    fz = static_cast<float>(z) * scale;
        float v = 0.f;
        if (kind == "value2") v = noise.value2(fx, fy);
        else if (kind == "value3") v = noise.value3(fx, fy, fz);
        else if (kind == "perlin2") v = noise.perlin2(fx, fy);
        else if (kind == "perlin3") v = noise.perlin3(fx, fy, fz);
        else if (kind == "simplex2") v = noise.simplex2(fx, fy);
        else if (kind == "simplex3") v = noise.simplex3(fx, fy, fz);
        else if (kind == "fbm2") v = noise.fbm2(fx, fy, octaves, base, lacunarity, gain);
        else if (kind == "fbm3") v = noise.fbm3(fx, fy, fz, octaves, base, lacunarity, gain);
        else if (kind == "ridged2") v = noise.ridged2(fx, fy, octaves, base, lacunarity, gain);
        else if (kind == "ridged3") v = noise.ridged3(fx, fy, fz, octaves, base, lacunarity, gain);
        else if (kind == "turbulence2") v = noise.turbulence2(fx, fy, octaves, base, lacunarity, gain);
        else if (kind == "turbulence3") v = noise.turbulence3(fx, fy, fz, octaves, base, lacunarity, gain);
        else { if (err) *err = "unknown noise kind: " + kind; return false; }
        values.push_back(jsonNumber(v));
        return true;
    };
    const io::Json& points = a.at("points");
    if (points.isArray() && !points.arr.empty()) {
        for (const io::Json& p : points.arr) {
            if (p.isArray() && p.arr.size() >= 2) {
                if (!evalOne(p.arr[0].asNumber(), p.arr[1].asNumber(),
                             p.arr.size() >= 3 ? p.arr[2].asNumber() : 0.0))
                    return jsonNull();
            }
        }
    } else {
        if (!evalOne(argNum(a, "x", 0.0), argNum(a, "y", 0.0), argNum(a, "z", 0.0))) return jsonNull();
    }
    return payload({{"kind", jsonString(kind)}, {"seed", jsonNumber(seed)},
                    {"values", jsonArray(std::move(values))}});
}

io::Json tProceduralMarchingCubes(const io::Json& a, ToolHost& host, std::string* err) {
    const std::string field = argStr(a, "field", "mandelbulb");
    const int res = clampInt(argInt(a, "resolution", 32), 8, 96);
    const float size = clampFloat(static_cast<float>(argNum(a, "size", 4.0)), 0.1f, 100.f);
    const float isolevel = static_cast<float>(argNum(a, "isolevel", 0.0));
    const float power = clampFloat(static_cast<float>(argNum(a, "power", 8.0)), 2.f, 16.f);
    const float half = size * 0.5f;
    const Vec3 mn{-half, -half, -half}, mx{half, half, half};
    std::function<float(const Vec3&)> fn;
    if (field == "mandelbulb") {
        fn = [power](const Vec3& p) { return procedural::sdf::mandelbulb(p, power); };
    } else if (field == "sphere") {
        fn = [half](const Vec3& p) { return procedural::sdf::sphere(p, half * 0.6f); };
    } else if (field == "box") {
        fn = [half](const Vec3& p) { return procedural::sdf::box(p, Vec3{half * 0.6f, half * 0.6f, half * 0.6f}); };
    } else if (field == "blob") {
        const procedural::Noise n(7u);
        fn = [&n, half](const Vec3& p) { return procedural::sdf::sphere(p, half * 0.45f) + 0.12f * n.simplex3(p.x, p.y, p.z); };
    } else { if (err) *err = "unknown field: " + field + " (mandelbulb|sphere|box|blob)"; return jsonNull(); }
    procedural::VolumeGrid grid = procedural::sampleField(fn, mn, mx, res, res, res);
    MeshData md = procedural::marchingCubes(grid, isolevel, Vec3{0.8f, 0.75f, 0.95f});
    if (md.vertexCount() == 0) { if (err) *err = "empty mesh (isolevel out of range?)"; return jsonNull(); }
    io::Json r = meshResult(host, a, "mc_" + field, md);
    r.obj["field"] = jsonString(field);
    return r;
}

io::Json tProceduralLsystem(const io::Json& a, ToolHost& host, std::string* err) {
    const std::string preset = argStr(a, "preset", "tree");
    procedural::LSystem ls;
    if (preset == "tree") ls = procedural::LSystem::makeTree(argInt(a, "variant", 0), static_cast<unsigned>(argInt(a, "seedJitter", 0)));
    else if (preset == "fern") ls = procedural::LSystem::makeFern();
    else if (preset == "bush") ls = procedural::LSystem::makeBush();
    else { if (err) *err = "unknown preset: " + preset + " (tree|fern|bush)"; return jsonNull(); }
    const int iters = argInt(a, "iterations", -1);
    if (iters >= 0) ls.iterations = clampInt(iters, 1, 8);
    if (a.contains("step")) ls.step = clampFloat(static_cast<float>(a.at("step").asNumber(ls.step)), 0.01f, 100.f);
    if (a.contains("angleDeg")) ls.angleDeg = clampFloat(static_cast<float>(a.at("angleDeg").asNumber(ls.angleDeg)), 1.f, 179.f);
    MeshData md = ls.generate();
    if (md.vertexCount() == 0) { if (err) *err = "empty L-system mesh"; return jsonNull(); }
    io::Json r = meshResult(host, a, "lsys_" + preset, md);
    r.obj["stringLength"] = jsonNumber(static_cast<double>(ls.derive().size()));
    return r;
}

io::Json tProceduralWfc(const io::Json& a, ToolHost& host, std::string* err) {
    const std::string preset = argStr(a, "preset", "dungeon");
    if (preset != "dungeon" && preset != "city") {
        if (err) *err = "unknown preset: " + preset + " (dungeon|city)";
        return jsonNull();
    }
    const int w = clampInt(argInt(a, "width", 8), 2, 32);
    const int h = clampInt(argInt(a, "height", 8), 2, 32);
    const unsigned seed = static_cast<unsigned>(argInt(a, "seed", 1));
    const float cellSize = clampFloat(static_cast<float>(argNum(a, "cellSize", 4.0)), 0.5f, 100.f);
    std::vector<procedural::WfcTile> tiles =
        preset == "city" ? procedural::makeCityTiles() : procedural::Wfc::makeDungeonTiles();
    procedural::Wfc wfc(w, h, preset == "city" ? "s" : "w");
    for (const procedural::WfcTile& t : tiles) wfc.addTile(t);
    const std::vector<procedural::WfcCell> cells = wfc.solve(seed);
    std::vector<io::Json> cellJson;
    int attached = 0;
    scene::Node* parent = host.scene ? findNode(*host.scene, argStr(a, "parent", "root")) : nullptr;
    const bool doAttach = argBool(a, "attach", false) && parent && host.meshDataResolver && host.meshArena;
    for (int z = 0; z < h; ++z) {
        for (int x = 0; x < w; ++x) {
            const procedural::WfcCell& c = cells[static_cast<std::size_t>(x) + w * z];
            if (c.tile < 0) continue;
            const std::string tname = tiles[static_cast<std::size_t>(c.tile)].name;
            cellJson.push_back(payload({{"x", jsonNumber(x)}, {"z", jsonNumber(z)},
                                        {"tile", jsonString(tname)}, {"rot", jsonNumber(c.rot)}}));
            if (doAttach) {
                const bool wall = tname.find("wall") != std::string::npos;
                const bool road = tname.find("street") != std::string::npos || tname == "cross" ||
                                  tname == "tE" || tname == "endE";
                const float height = wall ? 3.f : (road ? 0.15f : 4.f);
                MeshData box = boxMeshData(Vec3{cellSize * 0.5f, height * 0.5f, cellSize * 0.5f},
                                           wall ? Vec3{0.55f, 0.55f, 0.6f} : Vec3{0.7f, 0.65f, 0.55f});
                const Vec3 pos{(x + 0.5f) * cellSize - w * cellSize * 0.5f, height * 0.5f,
                               (z + 0.5f) * cellSize - h * cellSize * 0.5f};
                if (attachMeshData(host, "wfc_" + std::to_string(x) + "_" + std::to_string(z), box, parent, pos))
                    ++attached;
            }
        }
    }
    io::Json r = payload({{"preset", jsonString(preset)}, {"width", jsonNumber(w)}, {"height", jsonNumber(h)},
                          {"seed", jsonNumber(seed)}, {"cells", jsonArray(std::move(cellJson))},
                          {"attachedNodes", jsonNumber(attached)}});
    if (preset == "city")
        r.obj["roadsConnected"] = jsonBool(procedural::wfcRoadsConnected(cells, tiles, w, h));
    return r;
}

io::Json tProceduralVoronoi(const io::Json& a, ToolHost& host, std::string* err) {
    const int n = clampInt(argInt(a, "count", 24), 4, 400);
    const Vec2 mn = argVec2(a, "min", Vec2{-10.f, -10.f});
    const Vec2 mx = argVec2(a, "max", Vec2{10.f, 10.f});
    const unsigned seed = static_cast<unsigned>(argInt(a, "seed", 1));
    const float y0 = static_cast<float>(argNum(a, "y0", 0.0));
    const float y1 = static_cast<float>(argNum(a, "y1", 1.0));
    const float gap = clampFloat(static_cast<float>(argNum(a, "gap", 0.02)), 0.f, 0.4f);
    const float hj = clampFloat(static_cast<float>(argNum(a, "heightJitter", 0.0)), 0.f, 1.f);
    procedural::Voronoi2D v = procedural::voronoi2d(n, mn, mx, seed);
    if (v.points.empty()) { if (err) *err = "voronoi failed"; return jsonNull(); }
    MeshData md = procedural::extrudeCells(v, y0, y1, gap, hj, seed, Vec3{0.75f, 0.78f, 0.85f}, 0.15f);
    io::Json r = meshResult(host, a, "voronoi", md);
    r.obj["cellCount"] = jsonNumber(static_cast<double>(v.points.size()));
    return r;
}

io::Json tProceduralSdf(const io::Json& a, ToolHost& host, std::string* err) {
    const std::string prim = argStr(a, "primitive", "mandelbulb");
    const int res = clampInt(argInt(a, "resolution", 48), 8, 96);
    const float size = clampFloat(static_cast<float>(argNum(a, "size", 2.5)), 0.1f, 50.f);
    const float power = clampFloat(static_cast<float>(argNum(a, "power", 8.0)), 2.f, 16.f);
    const float half = size * 0.5f;
    const Vec3 mn{-half, -half, -half}, mx{half, half, half};
    std::function<float(const Vec3&)> fn;
    if (prim == "mandelbulb") fn = [power](const Vec3& p) { return procedural::sdf::mandelbulb(p, power); };
    else if (prim == "roundedBox") fn = [half](const Vec3& p) { return procedural::sdf::roundedBox(p, Vec3{half * 0.6f, half * 0.6f, half * 0.6f}, 0.2f); };
    else if (prim == "sphere") fn = [half](const Vec3& p) { return procedural::sdf::sphere(p, half * 0.7f); };
    else if (prim == "box") fn = [half](const Vec3& p) { return procedural::sdf::box(p, Vec3{half * 0.7f, half * 0.7f, half * 0.7f}); };
    else if (prim == "cylinder") fn = [half](const Vec3& p) { return procedural::sdf::cylinder(p - Vec3{0.f, half * 0.5f, 0.f}, half * 0.5f, half); };
    else { if (err) *err = "unknown primitive: " + prim; return jsonNull(); }
    MeshData md = procedural::meshFromSdf(fn, mn, mx, res, Vec3{0.85f, 0.7f, 0.95f});
    if (md.vertexCount() == 0) { if (err) *err = "empty SDF mesh"; return jsonNull(); }
    io::Json r = meshResult(host, a, "sdf_" + prim, md);
    r.obj["primitive"] = jsonString(prim);
    return r;
}

io::Json tProceduralCreature(const io::Json& a, ToolHost& host, std::string* err) {
    const std::string preset = argStr(a, "preset", "quadruped");
    if (preset != "quadruped" && preset != "reptile" && preset != "g32" && preset != "human") {
        if (err) *err = "unknown preset: " + preset + " (quadruped|reptile|g32|human)";
        return jsonNull();
    }
    const int res = clampInt(argInt(a, "resolution", 48), 16, 160);
    const unsigned seed = static_cast<unsigned>(argInt(a, "seed", 1));
    const bool zombie = argBool(a, "zombie", false);
    procedural::ZombieParams zp;
    zp.seed = seed;
    zp.decay = clampFloat(static_cast<float>(argNum(a, "decay", 0.7)), 0.f, 1.f);
    // human fantasy modes (skeleton -> musculature -> skin replaced per mode); exclusive with
    // the zombie mode, which rewrites the same stages
    const std::string modeName = argStr(a, "mode", "none");
    if (modeName != "none" && modeName != "robot" && modeName != "warrior" && modeName != "vampire" &&
        modeName != "demon") {
        if (err) *err = "unknown mode: " + modeName + " (none|robot|warrior|vampire|demon)";
        return jsonNull();
    }
    procedural::HumanModeParams mp;
    mp.mode = modeName == "robot" ? procedural::HumanMode::Robot
              : modeName == "warrior" ? procedural::HumanMode::Warrior
                                      : modeName == "vampire" ? procedural::HumanMode::Vampire
                                      : modeName == "demon"   ? procedural::HumanMode::Demon
                                                              : procedural::HumanMode::Normal;
    mp.wings = argBool(a, "wings", false);
    mp.strength = clampFloat(static_cast<float>(argNum(a, "modeStrength", 0.7)), 0.f, 1.f);
    mp.seed = seed;
    if (zombie && mp.mode != procedural::HumanMode::Normal) {
        if (err) *err = "zombie and mode are exclusive";
        return jsonNull();
    }
    if (preset == "quadruped" || preset == "reptile") {
        // G30 presets (zombie mode: posture/emaciation via the shared skeleton rules)
        procedural::Skeleton skel = preset == "reptile" ? procedural::makeReptile() : procedural::makeQuadruped();
        skel.finalize();
        if (zombie) procedural::zombifySkeleton(skel, zp);
        procedural::CreatureParams pr;
        if (a.contains("detailAmp"))
            pr.detailAmp = clampFloat(static_cast<float>(a.at("detailAmp").asNumber(pr.detailAmp)), 0.f, 0.2f);
        procedural::CreatureMesh cm = procedural::meshCreature(skel, pr, res, Vec3{0.75f, 0.6f, 0.45f});
        if (cm.mesh.vertexCount() == 0) { if (err) *err = "empty creature mesh"; return jsonNull(); }
        io::Json r = meshResult(host, a, "creature_" + preset, cm.mesh);
        r.obj["preset"] = jsonString(preset);
        r.obj["zombie"] = jsonBool(zombie);
        return r;
    }
    procedural::SurfaceMasks surf;
    std::map<std::string, io::Json> extra;
    procedural::Skeleton rigSkel;
    procedural::Gait rigGait;
    float rigBlend = 0.f;
    if (preset == "g32") {
        // G32 ecology -> blueprint -> layered anatomy, colored per vertex (UV-free)
        procedural::Ecology eco;
        eco.bodyMassKg = clampFloat(static_cast<float>(argNum(a, "massKg", 20.0)), 0.05f, 5000.f);
        const std::string loc = argStr(a, "locomotion", "quadruped");
        eco.locomotion = loc == "biped" ? procedural::Locomotion::Biped
                         : loc == "serpentine" ? procedural::Locomotion::Serpentine
                                               : procedural::Locomotion::Quadruped;
        const std::string diet = argStr(a, "diet", "omnivore");
        eco.diet = diet == "herbivore" ? procedural::Diet::Herbivore
                   : diet == "carnivore" ? procedural::Diet::Carnivore : procedural::Diet::Omnivore;
        procedural::Blueprint bp = procedural::deriveBlueprint(eco, seed);
        procedural::Skeleton skel = procedural::buildBlueprintSkeleton(bp);
        procedural::Anatomy an = procedural::deriveAnatomy(bp);
        procedural::Palette pal = procedural::derivePalette(eco);
        procedural::Pattern pt = procedural::derivePattern(eco, seed);
        pt.iterations = 300;
        if (zombie) {
            procedural::zombifySkeleton(skel, zp);
            an = procedural::zombifyAnatomy(an, skel, zp);
            pal = procedural::zombifyPalette(pal, zp);
        }
        surf = procedural::extractSurface(skel, an, res, Vec3{1.f, 1.f, 1.f});
        procedural::paintSurface(surf, skel, an, pal, pt);
        extra["bodyLength"] = jsonNumber(bp.bodyLength);
        procedural::Gait gait = procedural::deriveGait(bp);
        if (zombie) gait = procedural::zombifyGait(gait, zp);
        rigSkel = skel;
        rigGait = gait;
        rigBlend = an.skinBlendK;
    } else {
        // human of any sex and age
        procedural::HumanTraits t;
        t.sex = argStr(a, "sex", "female") == "male" ? procedural::Sex::Male : procedural::Sex::Female;
        t.ageYears = clampFloat(static_cast<float>(argNum(a, "age", 30.0)), 0.f, 100.f);
        t.skinTone = clampFloat(static_cast<float>(argNum(a, "skinTone", 0.35)), 0.f, 1.f);
        t.hairTone = clampFloat(static_cast<float>(argNum(a, "hairTone", 0.5)), 0.f, 1.f);
        t.bodyFat = clampFloat(static_cast<float>(argNum(a, "bodyFat", 0.35)), 0.f, 1.f);
        t.muscle = clampFloat(static_cast<float>(argNum(a, "muscle", 0.5)), 0.f, 1.f);
        t.heightScale = clampFloat(static_cast<float>(argNum(a, "heightScale", 1.0)), 0.8f, 1.25f);
        t.dimorphism = clampFloat(static_cast<float>(argNum(a, "dimorphism", 1.25)), 0.f, 1.5f);
        t.frame = clampFloat(static_cast<float>(argNum(a, "frame", 0.5)), 0.f, 1.f);
        t.fatDistribution = clampFloat(static_cast<float>(argNum(a, "fatDistribution", 0.0)), -1.f, 1.f);
        t.breastSize = clampFloat(static_cast<float>(argNum(a, "breastSize", -1.0)), -1.f, 1.f);
        {
            // face shape sliders -1 .. 1 (0 = unchanged), added to the seeded variation
            struct Slider { const char* name; float procedural::HumanFace::*field; };
            static const Slider kFace[] = {
                {"faceWidth", &procedural::HumanFace::width},          {"faceLength", &procedural::HumanFace::length},
                {"faceJaw", &procedural::HumanFace::jaw},              {"faceChin", &procedural::HumanFace::chin},
                {"faceChinWidth", &procedural::HumanFace::chinWidth},  {"faceCheekbones", &procedural::HumanFace::cheekbones},
                {"eyeSize", &procedural::HumanFace::eyeSize},          {"eyeSpacing", &procedural::HumanFace::eyeSpacing},
                {"eyeOpening", &procedural::HumanFace::eyeOpening},    {"browHeight", &procedural::HumanFace::browHeight},
                {"noseLength", &procedural::HumanFace::noseLength},    {"noseWidth", &procedural::HumanFace::noseWidth},
                {"noseBridge", &procedural::HumanFace::noseBridge},    {"lipFullness", &procedural::HumanFace::lipFullness},
                {"mouthWidth", &procedural::HumanFace::mouthWidth},    {"earSize", &procedural::HumanFace::earSize}};
            for (const Slider& s : kFace) t.face.*(s.field) = clampFloat(static_cast<float>(argNum(a, s.name, 0.0)), -1.f, 1.f);
            t.faceVariation = clampFloat(static_cast<float>(argNum(a, "faceVariation", 1.5)), 0.f, 3.f);
        }
        {
            const std::string hs = argStr(a, "hairStyle", "auto");
            t.hair = hs == "bald" ? procedural::HairStyle::Bald : hs == "short" ? procedural::HairStyle::Short
                     : hs == "long" ? procedural::HairStyle::Long : procedural::HairStyle::Auto;
            t.hairLength = clampFloat(static_cast<float>(argNum(a, "hairLength", -1.0)), -1.f, 0.7f);
            t.hairCurl = clampFloat(static_cast<float>(argNum(a, "hairCurl", -1.0)), -1.f, 1.f);
        }
        procedural::HumanBlueprint hb = procedural::deriveHumanBlueprint(t, seed);
        hb.strandHair = argBool(a, "hair", true);
        procedural::Skeleton skel = procedural::buildHumanSkeleton(hb);
        procedural::Anatomy an = procedural::deriveHumanAnatomy(hb);
        procedural::HumanLook look = procedural::deriveHumanLook(t, seed);
        if (zombie) {
            procedural::zombifySkeleton(skel, zp);
            an = procedural::zombifyAnatomy(an, skel, zp);
            look = procedural::zombifyLook(look, zp);
        } else {
            procedural::modeSkeleton(skel, mp);
            an = procedural::modeAnatomy(an, mp);
            look = procedural::modeLook(look, mp);
        }
        surf = procedural::extractSurface(skel, an, res, Vec3{1.f, 1.f, 1.f});
        procedural::paintHuman(surf, skel, hb, look, an);
        extra["stature"] = jsonNumber(hb.stature);
        if (argBool(a, "hair", true) && look.hairDensity > 0.f) { // strand hair (+ full beard)
            const fuhgl::render::MeshData hair = procedural::generateHair(skel, hb, look, an, {}, seed);
            extra["hairTriangles"] = jsonNumber(static_cast<double>(hair.indices.size() / 3));
            procedural::appendMesh(surf.mesh, hair);
        }
        procedural::Gait gait = procedural::deriveHumanGait(hb);
        if (zombie) gait = procedural::zombifyGait(gait, zp);
        else gait = procedural::modeGait(gait, mp);
        rigSkel = skel;
        rigGait = gait;
        rigBlend = an.skinBlendK;
    }
    if (surf.mesh.vertexCount() == 0) { if (err) *err = "empty creature mesh"; return jsonNull(); }
    // rig: joint hierarchy + skin weights + baked walk clip; exportGlb writes a skinned,
    // animated glTF binary (bind-pose mesh, one joint per skeleton node)
    const procedural::CreatureRig rig = procedural::buildRig(rigSkel);
    extra["joints"] = jsonNumber(static_cast<double>(rig.jointCount()));
    const std::string glbPath = argStr(a, "exportGlb", "");
    if (!glbPath.empty()) {
        const anim::SkinWeights sw = procedural::computeSkinWeights(surf.mesh, rigSkel, 0.35f * rigBlend);
        const std::string clipName = zombie ? "shamble" : (modeName == "none" ? "walk" : modeName);
        const anim::AnimationClip clip = procedural::bakeGaitClip(rigSkel, rig, rigGait, 24, clipName);
        std::string e;
        if (!procedural::exportRiggedGlb(glbPath, surf.mesh, sw, rig, {clip}, {}, &e)) {
            if (err) *err = e;
            return jsonNull();
        }
        extra["exportGlb"] = jsonString(glbPath);
        extra["clipSeconds"] = jsonNumber(clip.duration);
    }
    io::Json r = meshResult(host, a, preset == "human" ? "human" : "creature_g32", surf.mesh);
    r.obj["preset"] = jsonString(preset);
    r.obj["zombie"] = jsonBool(zombie);
    r.obj["mode"] = jsonString(modeName);
    for (const auto& kv : extra) r.obj[kv.first] = kv.second;
    return r;
}

/// @brief Builds the world node subtree under `parent` (terrain, tree/bush/rock/house
/// placements, per-city nodes, roads, bridges, baked clutter) — the attach half of
/// `procedural_worldgen`, shared by the direct path and the undoable
/// `GenerateWorldCommand`. Returns the world node (nullptr when nothing was attached);
/// `attachedOut` (optional) receives the attached mesh/node count.
scene::Node* attachGeneratedWorld(ToolHost& host, scene::Node* parent, const std::string& base,
                                  const procedural::GeneratedWorld& w, std::string* err,
                                  int* attachedOut = nullptr) {
    (void)err; // the attach helpers report failure by returning nullptr
    if (!host.meshDataResolver || !host.meshArena) return nullptr;
    int attachedDummy = 0;
    int& attached = attachedOut ? *attachedOut : attachedDummy; // sink when not tracked
    scene::Node* wnode = &parent->createChild(base);
    if (w.mode != procedural::WorldGenParams::Mode::City && w.gridW >= 2) {
        if (attachMeshData(host, base + "_terrain", terrainMeshData(w), wnode, Vec3{0.f, 0.f, 0.f}))
            ++attached;
    }
    auto placeAll = [&](const std::vector<procedural::PlacedMesh>& v, const char* prefix,
                        scene::Node* into = nullptr) {
        int cap = 256; // bound the node count per tool call
        for (const procedural::PlacedMesh& pm : v) {
            if (cap-- <= 0) break;
            scene::Node* n = attachMeshData(host, std::string(prefix) + "_" + std::to_string(attached),
                                            w.housePrototypes.empty() || pm.housePrototype < 0
                                                ? w.meshOf(pm) : w.houseOf(pm).mesh,
                                            into ? into : wnode, pm.position);
            if (n) {
                n->rotation = fuhgl::math::fromEuler(pm.rotY, 0.f, 0.f);
                n->scale = Vec3{pm.scale, pm.scale, pm.scale};
                ++attached;
            }
        }
    };
    // A house is several parts (walls, roof, glass, details, interior, door leaves) that the app gives
    // their own material. The editor has no texture sets, so the facade / roof mean colour is baked
    // into the vertex colours; every part becomes a child of one house node, which carries the
    // placement. (Before this only the walls were attached: no roofs, no windows, no interior.)
    auto placeHouses = [&](const std::vector<procedural::PlacedMesh>& v, const char* prefix, scene::Node* into,
                           bool civic) {
        int cap = 256;
        for (const procedural::PlacedMesh& pm : v) {
            if (cap-- <= 0) break;
            const procedural::PlacedMesh& src = civic ? pm : w.houseOf(pm);
            const Vec3 wallTint = civic ? Vec3{1.f, 1.f, 1.f}
                                        : procedural::facadeAverageColor(static_cast<procedural::FacadeMaterial>(src.facade));
            const Vec3 roofTint = civic ? Vec3{1.f, 1.f, 1.f}
                                        : procedural::roofAverageColor(static_cast<procedural::RoofMaterial>(src.roofMaterial));
            scene::Node* hn = &(into ? into : wnode)->createChild(std::string(prefix) + "_" + std::to_string(attached));
            hn->translation = pm.position;
            hn->rotation = fuhgl::math::fromEuler(pm.rotY, 0.f, 0.f);
            hn->scale = Vec3{pm.scale, pm.scale, pm.scale};
            struct Part { const char* name; const MeshData* md; Vec3 tint; };
            const Part parts[] = {{"walls", &src.mesh, wallTint},
                                  {"roof", &src.roofMesh, roofTint},
                                  {"details", &src.detailMesh, Vec3{1.f, 1.f, 1.f}},
                                  {"glass", &src.glassMesh, Vec3{1.f, 1.f, 1.f}},
                                  {"interior", &src.interiorMesh, Vec3{1.f, 1.f, 1.f}},
                                  {"doors", &src.doorMesh, Vec3{1.f, 1.f, 1.f}}};
            int made = 0;
            for (const Part& part : parts) {
                if (part.md->vertexCount() == 0) continue;
                MeshData md = *part.md;
                for (std::size_t i = 0; i < md.vertexCount(); ++i) {
                    float* c = &md.vertices[i * MeshData::kFloatsPerVertex + 6];
                    c[0] *= part.tint.x * pm.tint.x; c[1] *= part.tint.y * pm.tint.y; c[2] *= part.tint.z * pm.tint.z;
                }
                if (attachMeshData(host, part.name, md, hn, Vec3{0.f, 0.f, 0.f})) ++made;
            }
            if (made) ++attached;
        }
    };
    placeAll(w.trees, "tree");
    placeAll(w.bushes, "bush");
    placeAll(w.rocks, "rock");
    placeHouses(w.buildings, "house", nullptr, false);
    placeHouses(w.landmarks, "landmark", nullptr, true);
    if (w.cityWalls.vertexCount() && attachMeshData(host, base + "_citywall", w.cityWalls, wnode, Vec3{0.f, 0.f, 0.f})) ++attached;
    // world mode: every city under its own node at the city origin (city-local meshes)
    for (std::size_t ci = 0; ci < w.cities.size(); ++ci) {
        const procedural::PlacedCity& c = w.cities[ci];
        const std::string cn = base + "_city" + std::to_string(ci);
        scene::Node* cnode = &wnode->createChild(cn);
        cnode->translation = c.origin;
        if (c.ground.vertexCount() && attachMeshData(host, cn + "_ground", c.ground, cnode, Vec3{0.f, 0.f, 0.f})) ++attached;
        if (c.roads.vertexCount() && attachMeshData(host, cn + "_roads", c.roads, cnode, Vec3{0.f, 0.02f, 0.f})) ++attached;
        if (c.pavements.vertexCount() && attachMeshData(host, cn + "_pavements", c.pavements, cnode, Vec3{0.f, 0.01f, 0.f})) ++attached;
        placeHouses(c.buildings, "cityhouse", cnode, false);
        placeHouses(c.landmarks, "citylandmark", cnode, true);
        if (c.walls.vertexCount() && attachMeshData(host, cn + "_wall", c.walls, cnode, Vec3{0.f, 0.f, 0.f})) ++attached;
        placeAll(c.bushes, "citybush", cnode);
    }
    if (w.mode == procedural::WorldGenParams::Mode::City) {
        if (w.cityGround.vertexCount() && attachMeshData(host, base + "_ground", w.cityGround, wnode, Vec3{0.f, 0.f, 0.f})) ++attached;
        if (w.roads.vertexCount() && attachMeshData(host, base + "_roads", w.roads, wnode, Vec3{0.f, 0.02f, 0.f})) ++attached;
        if (w.pavements.vertexCount() && attachMeshData(host, base + "_pavements", w.pavements, wnode, Vec3{0.f, 0.01f, 0.f})) ++attached;
    } else {
        // G38 landscape: organic road ribbons, bridges, props (hamlet houses are in buildings)
        if (w.roads.vertexCount() && attachMeshData(host, base + "_roads", w.roads, wnode, Vec3{0.f, 0.02f, 0.f})) ++attached;
        if (w.bridges.vertexCount() && attachMeshData(host, base + "_bridges", w.bridges, wnode, Vec3{0.f, 0.f, 0.f}, 10)) ++attached; // matId 10 = bridge waterline in the lighting pass
        placeAll(w.roadProps, "roadprop");
        // G39a landscape: causal clutter baked into one static mesh (vertex colors per kind)
        if (!w.clutter.empty()) {
            fuhgl::render::MeshData baked;
            for (const auto& c : w.clutter) {
                const fuhgl::math::Mat4 m = fuhgl::math::translate(c.position) *
                                            fuhgl::math::rotateY(c.rotY) *
                                            fuhgl::math::scale({c.scale, c.scale, c.scale});
                const fuhgl::math::Mat3 m3(m);
                const std::uint32_t b0 = static_cast<std::uint32_t>(baked.vertexCount());
                for (std::size_t i = 0; i < c.mesh.vertexCount(); ++i) {
                    const float* v = &c.mesh.vertices[i * 11];
                    const fuhgl::math::Vec4 p = m * fuhgl::math::Vec4{v[0], v[1], v[2], 1.f};
                    const fuhgl::math::Vec3 n = fuhgl::math::normalize(m3 * fuhgl::math::Vec3{v[3], v[4], v[5]});
                    const float nv[11] = {p.x, p.y, p.z, n.x, n.y, n.z, v[6], v[7], v[8], v[9], v[10]};
                    baked.vertices.insert(baked.vertices.end(), nv, nv + 11);
                }
                for (const std::uint32_t idx : c.mesh.indices) baked.indices.push_back(b0 + idx);
            }
            if (baked.vertexCount() && attachMeshData(host, base + "_clutter", baked, wnode, Vec3{0.f, 0.f, 0.f})) ++attached;
        }
    }
    return wnode;
}

/// @brief 13e — one undoable "generate a procedural world" edit (the AI -> MCP -> Command
/// -> Engine pattern for world edits): execute generates the world (deterministic per
/// seed + parameters via the dmath layer) and attaches its node subtree; undo detaches
/// the WHOLE subtree keeping it alive (like DeleteNodeCommand); redo re-attaches it
/// unchanged. Not JSON-serializable (the full params record is not worth a replay
/// format yet — the command log still names the edit).
class GenerateWorldCommand : public command::Command {
public:
    GenerateWorldCommand(ToolHost& host, scene::Node* parent, procedural::WorldGenParams params,
                         std::string baseName)
        : host_(&host), parent_(parent), params_(std::move(params)), base_(std::move(baseName)) {}

    std::string name() const override { return "generateWorld"; }
    bool validate(std::string* err) const override {
        if (host_ == nullptr || parent_ == nullptr) {
            if (err) *err = "generateWorld: no host/parent";
            return false;
        }
        if (base_.empty()) {
            if (err) *err = "generateWorld: empty world node name";
            return false;
        }
        return true;
    }
    bool execute(std::string* err) override {
        if (kept_ != nullptr) { // undo: re-attach the SAME subtree (deterministic anyway)
            node_ = kept_.get();
            parent_->addChild(std::move(kept_));
            return true;
        }
        if (node_ != nullptr) return true; // idempotent
        *w_ = procedural::generateWorld(params_, &report_);
        node_ = attachGeneratedWorld(*host_, parent_, base_, *w_, err, &attached_);
        if (node_ != nullptr && host_->worldPublish) host_->worldPublish(base_, w_); // for world_spawn_life
        return node_ != nullptr;
    }
    void undo() override {
        if (node_ == nullptr) return;
        kept_ = parent_->takeChild(node_); // the whole world subtree stays alive for redo
        node_ = nullptr;
    }

    const procedural::GeneratedWorld& world() const { return *w_; }
    const procedural::WorldGenReport& report() const { return report_; }
    int attachedCount() const { return attached_; }
    scene::Node* node() const { return node_; }

private:
    ToolHost* host_;
    scene::Node* parent_;
    procedural::WorldGenParams params_;
    std::string base_;
    std::shared_ptr<procedural::GeneratedWorld> w_ = std::make_shared<procedural::GeneratedWorld>();
    procedural::WorldGenReport report_;
    int attached_ = 0;
    scene::Node* node_ = nullptr;
    std::unique_ptr<scene::Node> kept_;
};

/// @brief Spawn knobs shared by `procedural_worldgen` (humans/creatures args) and `world_spawn_life`.
procedural::SpawnParams spawnParamsFrom(const io::Json& a, unsigned seedDefault, int humansDefault, int creaturesDefault,
                                        int* resolution, bool* hair) {
    procedural::SpawnParams sp;
    sp.seed = static_cast<unsigned>(argInt(a, "spawnSeed", static_cast<int>(seedDefault)));
    sp.humans = clampInt(argInt(a, "humans", humansDefault), 0, 400);
    sp.creatures = clampInt(argInt(a, "creatures", creaturesDefault), 0, 800);
    sp.humanVariants = clampInt(argInt(a, "humanVariants", sp.humanVariants), 1, 12);
    sp.creatureVariants = clampInt(argInt(a, "creatureVariants", sp.creatureVariants), 1, 6);
    sp.minSpacing = clampFloat(static_cast<float>(argNum(a, "minSpacing", sp.minSpacing)), 0.5f, 50.f);
    *resolution = clampInt(argInt(a, "spawnResolution", 48), 16, 96);
    *hair = argBool(a, "spawnHair", true);
    return sp;
}

struct SpawnOutcome {
    int humans = 0, creatures = 0, prototypes = 0;
    bool attached = false;
    std::string node;
};

/// @brief Plans the placements for `w` and (with a GL mesh resolver) attaches them as ONE undoable
/// subtree below `worldNode`: every prototype mesh is built once and shared by all nodes standing
/// on the terrain. Without a resolver only the plan is computed (outcome.attached == false).
bool spawnLifeIntoWorld(ToolHost& host, scene::Node* worldNode, const procedural::GeneratedWorld& w,
                        const procedural::SpawnParams& sp, int resolution, bool hair, const std::string& lifeName,
                        SpawnOutcome& out, std::string* err) {
    const procedural::SpawnPlan plan = procedural::planSpawns(w, sp);
    out.humans = plan.humansPlaced;
    out.creatures = plan.creaturesPlaced;
    out.prototypes = static_cast<int>(plan.prototypes.size());
    if (plan.points.empty()) return true; // nothing can stand here (no land / no settlements): not an error
    if (!host.meshDataResolver || !host.meshArena || !worldNode) return true; // data-only host
    struct Proto {
        fuhgl::render::Mesh* mesh = nullptr;
        const MeshData* data = nullptr;
    };
    std::vector<Proto> protos;
    protos.reserve(plan.prototypes.size());
    for (const procedural::SpawnPrototype& pr : plan.prototypes) {
        Proto pe;
        MeshData md = procedural::buildSpawnPrototype(pr, resolution, hair);
        if (md.vertexCount() > 0) {
            if (host.meshDataArena) host.meshDataArena->push_back(std::make_unique<MeshData>(md));
            if (auto mesh = host.meshDataResolver(md)) {
                pe.mesh = mesh.get();
                pe.data = host.meshDataArena && !host.meshDataArena->empty() ? host.meshDataArena->back().get() : nullptr;
                host.meshArena->push_back(std::move(mesh));
            }
        }
        protos.push_back(pe);
    }
    // build the subtree detached, then attach it through one command (undo = detach, keep alive)
    scene::Node& life = worldNode->createChild(lifeName);
    int idx = 0;
    for (const procedural::SpawnPoint& pt : plan.points) {
        const Proto& pe = protos[static_cast<std::size_t>(pt.prototype)];
        if (!pe.mesh) continue;
        scene::Node& n = life.createChild((pt.kind == procedural::SpawnKind::Human ? "human_" : "creature_") + std::to_string(idx++));
        n.translation = pt.position;
        n.rotation = fuhgl::math::fromEuler(pt.rotY, 0.f, 0.f);
        scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(pe.mesh);
        e.meshData = pe.data;
        e.roughness = 0.7f;
    }
    std::shared_ptr<std::unique_ptr<scene::Node>> kept =
        std::make_shared<std::unique_ptr<scene::Node>>(worldNode->takeChild(&life));
    scene::Node* lifePtr = kept->get();
    out.attached = true;
    out.node = lifeName;
    if (!host.commands) { // direct: re-attach right away
        worldNode->addChild(std::move(*kept));
        return true;
    }
    return host.commands->execute(std::make_unique<command::LambdaCommand>(
        "spawnLife",
        [worldNode, kept, lifePtr](std::string*) {
            if (*kept) worldNode->addChild(std::move(*kept));
            return true;
        },
        [worldNode, kept, lifePtr]() { *kept = worldNode->takeChild(lifePtr); }), err);
}

io::Json tWorldSpawnLife(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.scene) { if (err) *err = "no scene in host"; return jsonNull(); }
    const std::string worldName = argStr(a, "world", "world");
    std::shared_ptr<const procedural::GeneratedWorld> world = host.worldLookup ? host.worldLookup(worldName) : nullptr;
    if (!world) {
        if (err) *err = "no generated world '" + worldName + "' in this session (run procedural_worldgen with attach:true first)";
        return jsonNull();
    }
    scene::Node* wnode = findNode(*host.scene, worldName);
    if (!wnode) {
        if (err) *err = "world node not found in the scene: " + worldName + " (deleted or undone?)";
        return jsonNull();
    }
    int res = 48;
    bool hair = true;
    const procedural::SpawnParams sp = spawnParamsFrom(a, world->seed, 12, 24, &res, &hair);
    std::string lifeName = argStr(a, "name", worldName + "_life");
    for (int n = 2; findNode(*host.scene, lifeName) != nullptr && n < 1000; ++n) lifeName = argStr(a, "name", worldName + "_life") + "_" + std::to_string(n);
    SpawnOutcome so;
    if (!spawnLifeIntoWorld(host, wnode, *world, sp, res, hair, lifeName, so, err)) return jsonNull();
    io::Json r = payload({{"world", jsonString(worldName)},
                          {"humans", jsonNumber(so.humans)},
                          {"creatures", jsonNumber(so.creatures)},
                          {"prototypes", jsonNumber(so.prototypes)},
                          {"attached", jsonBool(so.attached)}});
    if (so.attached) r.obj["node"] = jsonString(so.node);
    else if (so.humans + so.creatures == 0) r.obj["reason"] = jsonString("no placeable spot (water, steep ground or no settlements)");
    else r.obj["reason"] = jsonString("no GL mesh resolver in host (plan only)");
    return r;
}

/// @brief The original way to describe a world to `procedural_worldgen`: individual tool arguments
/// on top of the defaults (or, for mode "world", on top of worldPresetParams). Returns false + `err`.
bool worldParamsFromArgs(const io::Json& a, const std::string& mode, procedural::WorldGenParams& p, std::string* err) {
    const bool world = mode == "world";
    // world: start from the ready-made composition preset, the args below override it
    p = world ? procedural::worldPresetParams(static_cast<unsigned>(argInt(a, "seed", 1)))
                                         : procedural::WorldGenParams{};
    p.mode = world ? procedural::WorldGenParams::Mode::World
                   : mode == "city" ? procedural::WorldGenParams::Mode::City : procedural::WorldGenParams::Mode::Landscape;
    p.seed = static_cast<unsigned>(argInt(a, "seed", 1));
    p.worldSize = clampFloat(static_cast<float>(argNum(a, "worldSize", world ? p.worldSize : 200.0)), 10.f, 4000.f);
    p.terrainGrid = clampInt(argInt(a, "terrainGrid", world ? 129 : 65), 17, 193);
    p.terrainHeight = clampFloat(static_cast<float>(argNum(a, "terrainHeight", world ? p.terrainHeight : 18.0)), 0.5f, 200.f);
    p.treeCount = clampInt(argInt(a, "treeCount", world ? 300 : 40), 0, 400);
    p.bushCount = clampInt(argInt(a, "bushCount", world ? 300 : 60), 0, 400);
    p.rockCount = clampInt(argInt(a, "rockCount", world ? 60 : 20), 0, 200);
    p.erosionDroplets = clampInt(argInt(a, "erosionDroplets", world ? 2000 : 0), 0, 2000);
    p.thermalPasses = clampInt(argInt(a, "thermalPasses", world ? 4 : 0), 0, 16);
    p.cityGrid = clampInt(argInt(a, "cityGrid", 8), 3, 16);
    p.riverCount = clampInt(argInt(a, "riverCount", world ? p.riverCount : 0), 0, 20);
    p.settlementCount = clampInt(argInt(a, "settlementCount", world ? p.settlementCount : 3), 0, 12);
    p.housesPerSettlement = clampInt(argInt(a, "housesPerSettlement", world ? p.housesPerSettlement : 7), 0, 24);
    p.cityCount = clampInt(argInt(a, "cityCount", p.cityCount), 0, 4);
    p.villageCount = clampInt(argInt(a, "villageCount", p.villageCount), 0, 8);
    p.housesPerVillage = clampInt(argInt(a, "housesPerVillage", p.housesPerVillage), 0, 40);
    p.clutterCount = clampInt(argInt(a, "clutterCount", 1200), 0, 4000); // G39a causal clutter
    p.vegetationVariants = clampInt(argInt(a, "vegetationVariants", 0), 0, 32); // C3b prototype pools
    p.cityHouseVariants = clampInt(argInt(a, "cityHouseVariants", 0), 0, 32);   // C5 house pools
    // extended knobs: only applied when given, so presets and defaults stay untouched
    if (a.contains("era")) {
        procedural::Era e;
        if (!procedural::eraFromName(argStr(a, "era").c_str(), e)) {
            if (err) *err = "unknown era: " + argStr(a, "era") + " (modern|medieval|antique)";
            return false;
        }
        p.era = e;
    }
    auto numArg = [&](const char* k, float& v, float lo, float hi) {
        if (a.contains(k)) v = clampFloat(static_cast<float>(argNum(a, k, v)), lo, hi);
    };
    auto intArg = [&](const char* k, int& v, int lo, int hi) {
        if (a.contains(k)) v = clampInt(argInt(a, k, v), lo, hi);
    };
    if (a.contains("civicBuildings")) p.civicBuildings = argBool(a, "civicBuildings", p.civicBuildings);
    numArg("season", p.season, 0.f, 1.f);
    numArg("waterLevel", p.waterLevel, 0.f, 0.9f);
    numArg("lakeRadius", p.lakeRadius, 0.f, p.worldSize);
    intArg("octaves", p.octaves, 1, 10);
    numArg("noiseScale", p.noiseScale, 0.005f, 0.3f);
    numArg("warpStrength", p.warpStrength, 0.f, 20.f);
    numArg("heightExponent", p.heightExponent, 0.3f, 2.5f);
    intArg("terraceSteps", p.terraceSteps, 0, 16);
    numArg("treeMinDist", p.treeMinDist, 2.f, 40.f);
    intArg("grassBlades", p.grassBlades, 0, 20000);
    if (a.contains("lifeZones")) p.lifeZones = argBool(a, "lifeZones", p.lifeZones);
    if (a.contains("wetRoads")) p.wetRoads = argBool(a, "wetRoads", p.wetRoads);
    if (a.contains("roadSurface")) {
        const std::string rs = argStr(a, "roadSurface");
        if (rs == "asphalt") p.roadSurface = procedural::RoadSurface::Asphalt;
        else if (rs == "cobble") p.roadSurface = procedural::RoadSurface::Cobble;
        else if (rs == "paving") p.roadSurface = procedural::RoadSurface::Paving;
        else if (rs == "dirt") p.roadSurface = procedural::RoadSurface::Dirt;
        else {
            if (err) *err = "unknown roadSurface: " + rs + " (asphalt|cobble|paving|dirt)";
            return false;
        }
    }
    numArg("windSpeed", p.wind.baseSpeed, 0.f, 40.f);
    numArg("windGust", p.wind.gustAmp, 0.f, 30.f);
    if (a.contains("windDirection")) { // radians, 0 = +Z (same convention as weather_set)
        const float wd = clampFloat(static_cast<float>(argNum(a, "windDirection", 0.0)), 0.f, math::dmath::kTwoPi);
        p.wind.baseDir = Vec3{math::dmath::sin(wd), 0.f, math::dmath::cos(wd)};
    }
    // Phase 11: stop after a pipeline stage (fast previews: "terrain", "climate", ...)
    const std::string stopAfter = argStr(a, "stopAfter", "");
    if (!stopAfter.empty()) {
        bool known = false;
        for (int k = 0; k <= static_cast<int>(procedural::WorldStage::Done); ++k)
            if (stopAfter == procedural::worldStageName(static_cast<procedural::WorldStage>(k))) {
                p.stopAfter = static_cast<procedural::WorldStage>(k);
                known = true;
            }
        if (!known) {
            if (err) *err = "unknown stopAfter stage: " + stopAfter +
                            " (terrain|hydrology|climate|settlements|vegetation|life|city|done)";
            return false;
        }
    }
    return true;
}

/// @brief Tool arguments that do NOT describe the world itself (placement, naming, life, output):
/// allowed next to `params`; every other argument would be a second, conflicting description.
bool isNonWorldArg(const std::string& k) {
    static const char* const kNon[] = {"params", "returnParams", "attach", "name", "parent", "humans", "creatures",
                                       "humanVariants", "creatureVariants", "spawnSeed", "spawnResolution", "spawnHair"};
    for (const char* n : kNon)
        if (k == n) return true;
    return false;
}

io::Json tSimInit(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.simulation) {
        if (err) *err = "no simulation in host (this host does not offer one)";
        return jsonNull();
    }
    std::shared_ptr<const procedural::GeneratedWorld> world;
    std::string source;
    if (a.contains("world")) {
        source = argStr(a, "world");
        world = host.worldLookup ? host.worldLookup(source) : nullptr;
        if (!world) {
            if (err) *err = "no published world named '" + source + "' (make one with procedural_worldgen attach:true, or leave out `world` to generate here)";
            return jsonNull();
        }
    } else {
        const std::string mode = argStr(a, "mode", "landscape");
        if (mode != "landscape" && mode != "world") {
            if (err) *err = "unknown mode: " + mode + " (landscape|world: the simulation needs landscape maps)";
            return jsonNull();
        }
        procedural::WorldGenParams p;
        if (!worldParamsFromArgs(a, mode, p, err)) return jsonNull();
        world = std::make_shared<procedural::GeneratedWorld>(procedural::generateWorld(p, nullptr));
        source = "generated (" + mode + ", seed " + std::to_string(p.seed) + ")";
    }
    if (!host.simulation->init(*world)) {
        if (err) *err = "this world has no landscape maps to simulate";
        return jsonNull();
    }
    const world::SimStats s = host.simulation->stats();
    return payload({{"started", jsonBool(true)}, {"source", jsonString(source)},
                    {"gridW", jsonNumber(host.simulation->width())}, {"gridH", jsonNumber(host.simulation->height())},
                    {"cells", jsonNumber(s.cells)}, {"waterCells", jsonNumber(s.waterCells)},
                    {"hash", jsonNumber(static_cast<double>(host.simulation->hash()))}});
}

io::Json tProceduralWorldgen(const io::Json& a, ToolHost& host, std::string* err) {
    procedural::WorldGenParams p;
    std::string mode;
    std::string paramsWarning;
    if (a.contains("params")) {
        // `params`: the saved-world format of procedural/worldgen_json.hpp (the whole file or just its
        // "params" object). It replaces the individual arguments instead of mixing with them.
        for (const auto& kv : a.obj)
            if (!isNonWorldArg(kv.first)) {
                if (err) *err = "params describes the whole world: remove the argument '" + kv.first +
                                "' or put it into params";
                return jsonNull();
            }
        const io::Json& pj = a.at("params");
        if (!pj.isObject()) {
            if (err) *err = "params: expected an object (the worldgen JSON, see worldgen_json.hpp)";
            return jsonNull();
        }
        io::Json file;
        if (pj.contains("params") || pj.contains("format") || pj.contains("worldVersion")) file = pj;
        else file.type = io::Json::Type::Object, file.obj["params"] = pj;
        int fileVersion = procedural::kWorldVersion;
        if (!procedural::worldGenParamsFromJson(file, p, err, &fileVersion)) return jsonNull();
        if (fileVersion < procedural::kWorldVersion)
            paramsWarning = "params were saved with world version " + std::to_string(fileVersion) +
                            "; this engine is at " + std::to_string(procedural::kWorldVersion) +
                            ", so the seed may give a different world";
        mode = p.mode == procedural::WorldGenParams::Mode::World ? "world"
               : p.mode == procedural::WorldGenParams::Mode::City ? "city" : "landscape";
    } else {
        mode = argStr(a, "mode", "landscape");
        if (mode != "landscape" && mode != "city" && mode != "world") {
            if (err) *err = "unknown mode: " + mode + " (landscape|city|world)";
            return jsonNull();
        }
        if (!worldParamsFromArgs(a, mode, p, err)) return jsonNull();
    }
    // humans / creatures to project into the generated world (needs attach:true; see world_spawn_life)
    int spawnRes = 48;
    bool spawnHair = true;
    const procedural::SpawnParams spawnParams = spawnParamsFrom(a, p.seed, 0, 0, &spawnRes, &spawnHair);
    procedural::WorldGenReport report;
    int attached = 0;
    scene::Node* parent = host.scene ? findNode(*host.scene, argStr(a, "parent", "root")) : nullptr;
    const bool doAttach = argBool(a, "attach", false) && parent && host.meshDataResolver && host.meshArena;
    const std::string base = argStr(a, "name", "world");
    const procedural::GeneratedWorld* w = nullptr;
    scene::Node* worldNode = nullptr;
    std::shared_ptr<procedural::GeneratedWorld> directPtr; // the non-command path owns the world here
    if (doAttach && host.commands) {
        // 13e: generation + attach as ONE undoable command (AI -> MCP -> Command -> Engine);
        // the command owns the generated world (no copy)
        auto cmd = std::make_unique<GenerateWorldCommand>(host, parent, p, base);
        GenerateWorldCommand* raw = cmd.get();
        if (!host.commands->execute(std::move(cmd), err)) return jsonNull();
        w = &raw->world();
        report = raw->report();
        attached = raw->attachedCount();
        worldNode = raw->node();
    } else {
        directPtr = std::make_shared<procedural::GeneratedWorld>(procedural::generateWorld(p, &report));
        w = directPtr.get();
        if (doAttach) {
            worldNode = attachGeneratedWorld(host, parent, base, *w, err, &attached);
            if (!worldNode) {
                if (err) *err = "worldgen: nothing attached (no resolver/arena)";
                return jsonNull();
            }
            if (host.worldPublish) host.worldPublish(base, directPtr);
        }
    }
    SpawnOutcome life;
    if (doAttach && worldNode && (spawnParams.humans > 0 || spawnParams.creatures > 0)) {
        std::string lerr;
        if (!spawnLifeIntoWorld(host, worldNode, *w, spawnParams, spawnRes, spawnHair, base + "_life", life, &lerr)) {
            if (err) *err = "world generated, but placing life failed: " + lerr;
            return jsonNull();
        }
    }
    io::Json res = payload({{"mode", jsonString(mode)}, {"seed", jsonNumber(p.seed)},
                    {"gridW", jsonNumber(w->gridW)}, {"gridH", jsonNumber(w->gridH)},
                    {"heightScale", jsonNumber(w->heightScale)},
                    {"waterLevelWorld", jsonNumber(w->waterLevelWorld)},
                    {"trees", jsonNumber(static_cast<double>(w->trees.size()))},
                    {"bushes", jsonNumber(static_cast<double>(w->bushes.size()))},
                    {"rocks", jsonNumber(static_cast<double>(w->rocks.size()))},
                    {"buildings", jsonNumber(static_cast<double>(w->buildings.size()))},
                    {"cities", jsonNumber(static_cast<double>(w->cities.size()))},
                    {"settlements", jsonNumber(static_cast<double>(w->settlements.size()))},
                    {"cityCells", jsonNumber(static_cast<double>(w->cells.size()))},
                    {"settlements", jsonNumber(static_cast<double>(w->settlements.size()))},
                    {"roadProps", jsonNumber(static_cast<double>(w->roadProps.size()))},
                    {"clutter", jsonNumber(static_cast<double>(w->clutter.size()))},
                    {"lifeZones", jsonNumber(static_cast<double>(w->lifeZones.size()))},
                    {"attachedNodes", jsonNumber(attached)},
                    {"humans", jsonNumber(life.humans)},
                    {"creatures", jsonNumber(life.creatures)},
                    {"worldHash", jsonString(procedural::worldHash(*w).hex())},
                    {"stages", [&] {
                         std::vector<io::Json> st;
                         for (const procedural::WorldStageRecord& r : report.stages)
                             st.push_back(jsonObject({{"stage", jsonString(procedural::worldStageName(r.stage))},
                                                      {"ms", jsonNumber(r.ms)}}));
                         return jsonArray(std::move(st));
                     }()}});
    // the world is (worldVersion, params): the version it was generated with, and on request the
    // effective params in the saved-world format, so a client can store the world and send it back
    res.obj["worldVersion"] = jsonNumber(procedural::kWorldVersion);
    if (!paramsWarning.empty()) res.obj["warning"] = jsonString(paramsWarning);
    if (argBool(a, "returnParams", false)) res.obj["params"] = procedural::worldGenParamsToJson(p);
    return res;
}


// --- single houses: procedural_house + house_fit ----------------------------------------------------

namespace {

const char* kFurnitureNames[] = {"table", "chair", "bed", "wardrobe", "tub", "basin", "shelf", "sofa", "nightstand", "toilet"};

bool furnitureKindFromName(const std::string& n, procedural::FurnitureKind& out) {
    for (int i = 0; i < 10; ++i)
        if (n == kFurnitureNames[i]) { out = static_cast<procedural::FurnitureKind>(i); return true; }
    return false;
}

/// The generation arguments of the houses made by `procedural_house`, kept per house node so that
/// `house_fit` can rebuild the same plan (generation is deterministic) and put one part into it.
struct HouseRecord {
    procedural::HouseGenerator::Params params;
    const scene::Node* node = nullptr;
};
std::map<std::string, HouseRecord>& houseRecords() {
    static std::map<std::string, HouseRecord> r; // tools run on one thread (the host's)
    return r;
}

bool houseParamsFromArgs(const io::Json& a, procedural::HouseGenerator::Params& p, std::string* err) {
    using procedural::HouseGenerator;
    p.seed = static_cast<unsigned>(std::max(0, argInt(a, "seed", 1)));
    p.width = clampFloat(static_cast<float>(argNum(a, "width", 7.0)), 1.0f, 40.f);
    p.depth = clampFloat(static_cast<float>(argNum(a, "depth", 6.0)), 1.0f, 40.f);
    p.floors = clampInt(argInt(a, "floors", 2), 1, 8);
    p.floorHeight = clampFloat(static_cast<float>(argNum(a, "floorHeight", 2.8)), 2.2f, 5.f);
    const std::string style = argStr(a, "style", "town");
    if (style == "village") p.style = procedural::HouseStyle::Village;
    else if (style == "town") p.style = procedural::HouseStyle::Town;
    else if (style == "highrise") p.style = procedural::HouseStyle::Highrise;
    else { if (err) *err = "unknown style: " + style + " (village|town|highrise)"; return false; }
    const std::string facade = argStr(a, "facade", "brick");
    static const char* fn[] = {"brick", "plaster", "stone", "wood", "adobe", "concrete"};
    int fi = -1;
    for (int i = 0; i < 6; ++i) if (facade == fn[i]) fi = i;
    if (fi < 0) { if (err) *err = "unknown facade: " + facade + " (brick|plaster|stone|wood|adobe|concrete)"; return false; }
    p.facade = static_cast<procedural::FacadeMaterial>(fi);
    p.context.wealth = clampFloat(static_cast<float>(argNum(a, "wealth", 0.5)), 0.f, 1.f);
    p.context.density = clampFloat(static_cast<float>(argNum(a, "density", 0.5)), 0.f, 1.f);
    p.context.temperature = clampFloat(static_cast<float>(argNum(a, "temperature", 0.5)), 0.f, 1.f);
    p.context.precipitation = clampFloat(static_cast<float>(argNum(a, "precipitation", 0.5)), 0.f, 1.f);
    p.context.humidity = clampFloat(static_cast<float>(argNum(a, "humidity", 0.5)), 0.f, 1.f);
    if (a.contains("era")) {
        procedural::Era e;
        if (!procedural::eraFromName(argStr(a, "era").c_str(), e)) {
            if (err) *err = "unknown era: " + argStr(a, "era");
            return false;
        }
        p.context.era = e;
    }
    p.interior = argBool(a, "interior", true);
    p.fitDoors = argBool(a, "fitDoors", true);
    p.fitWindows = argBool(a, "fitWindows", true);
    p.furnish = argBool(a, "furnish", true);
    return true;
}

io::Json slotListJson(const procedural::Floorplan& fp) {
    std::vector<io::Json> doors, windows, furn;
    for (std::size_t i = 0; i < fp.doors.size(); ++i) {
        const procedural::PlanDoor& d = fp.doors[i];
        doors.push_back(jsonObject({{"index", jsonNumber(static_cast<double>(i))}, {"exterior", jsonBool(d.exterior)},
                                    {"axis", jsonNumber(d.axis)}, {"fixed", jsonNumber(d.fixed)}, {"center", jsonNumber(d.center)},
                                    {"width", jsonNumber(d.width)}, {"height", jsonNumber(d.height)},
                                    {"floor0", jsonNumber(d.floor0)}, {"floor1", jsonNumber(d.floor1)}}));
    }
    for (std::size_t i = 0; i < fp.windows.size(); ++i) {
        const procedural::PlanWindow& w = fp.windows[i];
        windows.push_back(jsonObject({{"index", jsonNumber(static_cast<double>(i))}, {"room", jsonNumber(w.room)},
                                      {"axis", jsonNumber(w.axis)}, {"fixed", jsonNumber(w.fixed)}, {"center", jsonNumber(w.center)},
                                      {"width", jsonNumber(w.width)}, {"sill", jsonNumber(w.sill)}, {"height", jsonNumber(w.height)},
                                      {"floor0", jsonNumber(w.floor0)}, {"floor1", jsonNumber(w.floor1)}}));
    }
    for (std::size_t i = 0; i < fp.furniture.size(); ++i) {
        const procedural::FurnitureSlot& f = fp.furniture[i];
        furn.push_back(jsonObject({{"index", jsonNumber(static_cast<double>(i))},
                                   {"kind", jsonString(kFurnitureNames[static_cast<int>(f.kind)])},
                                   {"room", jsonNumber(f.room)}, {"floor", jsonNumber(f.floor)},
                                   {"position", jsonArray({jsonNumber(f.x), jsonNumber(f.y), jsonNumber(f.z)})},
                                   {"rotY", jsonNumber(f.rotY)}, {"placed", jsonBool(f.placed)}}));
    }
    return payload({{"doors", jsonArray(std::move(doors))}, {"windows", jsonArray(std::move(windows))},
                    {"furniture", jsonArray(std::move(furn))}});
}

/// Appends `src` moved by `m` (positions + normals) to `dst`.
void appendMoved(MeshData& dst, const MeshData& src, const fuhgl::math::Mat4& m) {
    const fuhgl::math::Mat3 m3(m);
    const std::uint32_t base = static_cast<std::uint32_t>(dst.vertexCount());
    for (std::size_t i = 0; i < src.vertexCount(); ++i) {
        const float* v = &src.vertices[i * MeshData::kFloatsPerVertex];
        const fuhgl::math::Vec4 q = m * fuhgl::math::Vec4{v[0], v[1], v[2], 1.f};
        const Vec3 n = fuhgl::math::normalize(m3 * Vec3{v[3], v[4], v[5]});
        dst.vertices.insert(dst.vertices.end(), {q.x, q.y, q.z, n.x, n.y, n.z});
        for (int k = 6; k < MeshData::kFloatsPerVertex; ++k) dst.vertices.push_back(v[k]);
    }
    for (std::uint32_t idx : src.indices) dst.indices.push_back(base + idx);
}

} // namespace

io::Json tProceduralHouse(const io::Json& a, ToolHost& host, std::string* err) {
    procedural::HouseGenerator::Params p;
    if (!houseParamsFromArgs(a, p, err)) return jsonNull();
    const procedural::HouseMesh hm = procedural::HouseGenerator{}.generate(p);
    const std::string name = argStr(a, "name", "house");
    io::Json res = payload({{"seed", jsonNumber(p.seed)},
                            {"roofType", jsonNumber(static_cast<int>(hm.spec.roofType))},
                            {"floors", jsonNumber(hm.spec.floors)},
                            {"rooms", jsonNumber(hm.spec.roomCount)},
                            {"doorCount", jsonNumber(hm.spec.doorCount)},
                            {"windowCount", jsonNumber(hm.spec.windowCount)},
                            {"furniture", jsonNumber(hm.spec.furniture)},
                            {"walkable", jsonBool(hm.spec.hasInterior)},
                            {"vertices", jsonNumber(static_cast<double>(hm.walls.vertexCount() + hm.roof.vertexCount() +
                                                                        hm.details.vertexCount() + hm.glass.vertexCount() +
                                                                        hm.interior.vertexCount() + hm.doors.vertexCount()))}});
    res.obj["slots"] = slotListJson(hm.floorplan);
    if (argBool(a, "attach", false)) {
        scene::Node* parent = host.scene ? findNode(*host.scene, argStr(a, "parent", "root")) : nullptr;
        if (!parent || !host.meshDataResolver || !host.meshArena) {
            if (err) *err = "procedural_house: no scene or GL mesh resolver in this host (attach needs both)";
            return jsonNull();
        }
        scene::Node* hn = &parent->createChild(name);
        hn->translation = argVec3(a, "translation", Vec3{0.f, 0.f, 0.f});
        hn->rotation = fuhgl::math::fromEuler(static_cast<float>(argNum(a, "rotY", 0.0)), 0.f, 0.f);
        const Vec3 wallTint = procedural::facadeAverageColor(hm.spec.facade);
        const Vec3 roofTint = procedural::roofAverageColor(hm.spec.roofMaterial);
        struct Part { const char* name; const MeshData* md; Vec3 tint; };
        const Part parts[] = {{"walls", &hm.walls, wallTint}, {"roof", &hm.roof, roofTint}, {"details", &hm.details, {1.f, 1.f, 1.f}},
                              {"glass", &hm.glass, {1.f, 1.f, 1.f}}, {"interior", &hm.interior, {1.f, 1.f, 1.f}},
                              {"doors", &hm.doors, {1.f, 1.f, 1.f}}};
        for (const Part& part : parts) {
            if (part.md->vertexCount() == 0) continue;
            MeshData md = *part.md;
            for (std::size_t i = 0; i < md.vertexCount(); ++i) {
                float* c = &md.vertices[i * MeshData::kFloatsPerVertex + 6];
                c[0] *= part.tint.x; c[1] *= part.tint.y; c[2] *= part.tint.z;
            }
            attachMeshData(host, part.name, md, hn, Vec3{0.f, 0.f, 0.f});
        }
        houseRecords()[name] = HouseRecord{p, hn};
        res.obj["node"] = jsonString(name);
    }
    return res;
}

io::Json tHouseFit(const io::Json& a, ToolHost& host, std::string* err) {
    const std::string houseName = argStr(a, "house");
    scene::Node* hn = host.scene ? findNode(*host.scene, houseName) : nullptr;
    const auto it = houseRecords().find(houseName);
    if (houseName.empty() || !hn || it == houseRecords().end() || it->second.node != hn) {
        if (err) *err = "house_fit: '" + houseName + "' is not a house made by procedural_house attach:true in this session";
        return jsonNull();
    }
    const std::string what = argStr(a, "part");
    procedural::HouseGenerator::Params p = it->second.params;
    p.fitDoors = p.fitWindows = true; // plan + slots do not depend on the switches (same random stream)
    const procedural::HouseMesh hm = procedural::HouseGenerator{}.generate(p);
    const procedural::Floorplan& fp = hm.floorplan;
    const int index = argInt(a, "index", -1);
    if (index < 0) {
        if (err) *err = "house_fit: `index` is needed (see the slots of procedural_house)";
        return jsonNull();
    }
    std::string nodeName;
    if (what == "door") {
        if (index >= static_cast<int>(fp.doors.size())) { if (err) *err = "house_fit: no door " + std::to_string(index); return jsonNull(); }
        MeshData frame, leaf;
        procedural::HouseGenerator::buildDoor(fp.doors[index], fp.wallThickness, p.floorHeight, frame, leaf,
                                              static_cast<float>(argNum(a, "openAngle", 0.3)));
        nodeName = "door_" + std::to_string(index);
        scene::Node* n = &hn->createChild(nodeName);
        attachMeshData(host, "frame", frame, n, Vec3{0.f, 0.f, 0.f});
        if (leaf.vertexCount()) attachMeshData(host, "leaf", leaf, n, Vec3{0.f, 0.f, 0.f});
    } else if (what == "window") {
        if (index >= static_cast<int>(fp.windows.size())) { if (err) *err = "house_fit: no window " + std::to_string(index); return jsonNull(); }
        MeshData frame, glass;
        procedural::HouseGenerator::buildWindow(fp.windows[index], fp.wallThickness, p.floorHeight, frame, glass,
                                                argBool(a, "shutters", false));
        nodeName = "window_" + std::to_string(index);
        scene::Node* n = &hn->createChild(nodeName);
        attachMeshData(host, "frame", frame, n, Vec3{0.f, 0.f, 0.f});
        if (glass.vertexCount()) attachMeshData(host, "glass", glass, n, Vec3{0.f, 0.f, 0.f});
    } else if (what == "furniture") {
        if (index >= static_cast<int>(fp.furniture.size())) { if (err) *err = "house_fit: no furniture slot " + std::to_string(index); return jsonNull(); }
        const procedural::FurnitureSlot& f = fp.furniture[index];
        procedural::FurnitureKind kind = f.kind;
        if (a.contains("kind") && !furnitureKindFromName(argStr(a, "kind"), kind)) {
            if (err) *err = "house_fit: unknown furniture kind: " + argStr(a, "kind");
            return jsonNull();
        }
        MeshData piece;
        appendMoved(piece, procedural::HouseGenerator::buildFurniture(kind),
                    fuhgl::math::translate({f.x, f.y, f.z}) * fuhgl::math::rotateY(f.rotY));
        nodeName = std::string("furniture_") + std::to_string(index) + "_" + kFurnitureNames[static_cast<int>(kind)];
        attachMeshData(host, nodeName, piece, hn, Vec3{0.f, 0.f, 0.f});
    } else {
        if (err) *err = "house_fit: unknown part '" + what + "' (door|window|furniture)";
        return jsonNull();
    }
    return payload({{"house", jsonString(houseName)}, {"part", jsonString(what)}, {"index", jsonNumber(index)},
                    {"node", jsonString(nodeName)}});
}

} // namespace tc
} // namespace fuhglgraphics::mcp
