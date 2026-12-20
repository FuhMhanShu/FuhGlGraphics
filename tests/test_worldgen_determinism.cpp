// P3 — deterministic worldgen (label "unit", pure CPU, no GL): the same seed + parameters
// must produce the very same world — bitwise heightmap/splatmap AND an equal per-stage
// world hash (the docs' "Determinismus" rule). A different seed must change the hash.
// (Cross-machine bit-identity is guaranteed by the dmath layer once the generators are
// wired to it — docs/developer/architecture.md §10.)

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/procedural/worldgen.hpp>

#include <cstdio>
#include <cstring>

namespace {

using namespace fuhglgraphics::procedural;

WorldGenParams landscapeParams() {
    WorldGenParams p;
    p.mode = WorldGenParams::Mode::Landscape;
    p.seed = 42u;
    p.worldSize = 120.f;
    p.terrainGrid = 65;
    p.terrainHeight = 12.f;
    p.waterLevel = 0.35f;
    p.treeCount = 40;
    p.bushCount = 25;
    return p;
}

void testSameSeedSameWorld() {
    const WorldGenParams p = landscapeParams();
    const GeneratedWorld w1 = generateWorld(p);
    const GeneratedWorld w2 = generateWorld(p);
    CHECK(w1.heightmap.size() == w2.heightmap.size());
    CHECK(w1.heightmap.size() > 0);
    CHECK(std::memcmp(w1.heightmap.data(), w2.heightmap.data(),
                      w1.heightmap.size() * sizeof(float)) == 0);
    CHECK(w1.splatmap.size() == w2.splatmap.size());
    CHECK(std::memcmp(w1.splatmap.data(), w2.splatmap.data(), w1.splatmap.size()) == 0);
}

void testSameSeedSameStageHashes() {
    const WorldGenParams p = landscapeParams();
    WorldGenReport r1, r2;
    const GeneratedWorld w1 = generateWorld(p, &r1);
    const GeneratedWorld w2 = generateWorld(p, &r2);
    CHECK(r1.stages.size() == r2.stages.size());
    CHECK(r1.stages.size() > 0);
    for (std::size_t i = 0; i < r1.stages.size(); ++i) {
        CHECK(r1.stages[i].stage == r2.stages[i].stage);
        CHECK(r1.stages[i].hash == r2.stages[i].hash);
    }
    CHECK(r1.firstDivergence(r2) == WorldStage::Done); // no stage diverged
    const WorldHash h1 = worldHash(w1);
    const WorldHash h2 = worldHash(w2);
    CHECK(h1.exact == h2.exact);
    CHECK(h1.quantized == h2.quantized);
    CHECK(h1.hex() == h2.hex());
    CHECK(h1.hex().size() == 16);
}

void testSeedChangesTheWorld() {
    WorldGenParams p = landscapeParams();
    const GeneratedWorld w1 = generateWorld(p);
    p.seed = p.seed + 1u;
    const GeneratedWorld w2 = generateWorld(p);
    const WorldHash h1 = worldHash(w1);
    const WorldHash h2 = worldHash(w2);
    CHECK(h1.quantized != h2.quantized);
}

void testStageHashesAreRecorded() {
    const WorldGenParams p = landscapeParams();
    WorldGenReport report;
    const GeneratedWorld w = generateWorld(p, &report);
    CHECK(report.stages.size() >= 5); // terrain..vegetation at least
    CHECK(report.totalMs > 0.0);
    bool allHashed = true;
    for (const WorldStageRecord& stage : report.stages)
        allHashed = allHashed && stage.hash != 0;
    CHECK(allHashed);
    // the last run stage's cumulative hash is the final world hash (the parts cover a
    // fixed set of stages, not exactly the ones this mode ran)
    CHECK(report.stages.back().hash == worldHash(w).quantized);
    CHECK(worldHash(w).parts.size() >= 5);
}

// THE cross-machine gate (the docs' "Determinismus" rule, docs/developer/architecture.md §10): the world
// pipeline runs entirely on the dmath layer (no libm in the result bits, -ffp-contract=off),
// so the same seed + parameters must produce this EXACT hash on every machine/compiler.
// On divergence the stage report above names the first stage that flipped.
void testGoldenWorldHash() {
    const WorldGenParams p = landscapeParams();
    WorldGenReport report;
    const GeneratedWorld world = generateWorld(p, &report);
    const WorldHash h = worldHash(world);
    // printed unconditionally: a failure on ONE platform must show that platform's hash and
    // the per-stage hashes (the first differing entry names the stage where it diverges),
    // otherwise "stale golden" and "non-deterministic math" cannot be told apart in the log
    std::printf("worldgen golden hash: quantized %s, exact %016llx\n", h.hex().c_str(),
                static_cast<unsigned long long>(h.exact));
    std::printf("worldgen stage hashes (cumulative, quantized):");
    for (const WorldStageRecord& r : report.stages)
        std::printf(" %s=%016llx", worldStageName(r.stage),
                    static_cast<unsigned long long>(r.hash));
    std::printf("\nworldgen counts: settlements %zu, buildings %zu, roadProps %zu, trees %zu,"
                " bushes %zu, rocks %zu, clutter %zu\n",
                world.settlements.size(), world.buildings.size(), world.roadProps.size(),
                world.trees.size(), world.bushes.size(), world.rocks.size(), world.clutter.size());
    // the quantized stage hashes above hide last-bit jitter; the exact hash after each stage
    // (pipeline stopped there) is what tells "sub-quantum jitter" from "different layout"
    const WorldStage kStages[] = {WorldStage::Terrain, WorldStage::Hydrology, WorldStage::Climate,
                                  WorldStage::Settlements, WorldStage::Vegetation, WorldStage::Life};
    std::printf("worldgen stage exact:");
    for (const WorldStage s : kStages) {
        WorldGenParams ps = p;
        ps.stopAfter = s;
        const WorldHash hs = worldHash(generateWorld(ps));
        std::printf(" %s=%016llx", worldStageName(s), static_cast<unsigned long long>(hs.exact));
    }
    std::printf("\n");
    CHECK(h.hex() == "67c2df33e1228ea7"); // quantized: robust against last-bit jitter
    CHECK(h.exact == 0xeb14d8665723207dull); // bit-identical world (dmath + no contraction)
    // The two hashes above were re-pinned for world version 3 (house furniture, bathrooms, hollow annex and
    // garage); they were unchanged since version 1 before that (version 2 only changed bridge decks, this world
    // has none). Re-pinning them means the world of existing params changed: bump kWorldVersion (worldgen.hpp)
    // in the same change and update this line.
    CHECK(kWorldVersion == 4);
}

// PI-5: progress callback (monotonic, ends at 1) and cooperative cancel between stages. Neither may
// change the generated data of the stages that did run.
void testProgressAndCancel() {
    WorldGenParams p = landscapeParams();
    std::vector<float> fr;
    std::vector<WorldStage> st;
    p.progress = [&](WorldStage s, float f) { st.push_back(s); fr.push_back(f); };
    const GeneratedWorld full = generateWorld(p);
    CHECK(!full.cancelled);
    CHECK(!fr.empty());
    for (std::size_t i = 1; i < fr.size(); ++i) CHECK(fr[i] >= fr[i - 1]);
    CHECK(fr.back() == 1.f);

    // cancel requested from the progress callback after the first stage
    std::atomic<bool> cancel{false};
    WorldGenParams q = landscapeParams();
    q.cancel = &cancel;
    q.progress = [&](WorldStage, float) { cancel.store(true); };
    WorldGenReport rep;
    const GeneratedWorld part = generateWorld(q, &rep);
    CHECK(part.cancelled);
    CHECK(rep.cancelled);
    CHECK(rep.stages.size() == 1); // stopped right after Terrain
    CHECK(part.trees.empty()); // vegetation stage did not run

    // a cancel that is never set changes nothing: same hash as without the pointer
    std::atomic<bool> never{false};
    WorldGenParams r = landscapeParams();
    r.cancel = &never;
    CHECK(worldHash(generateWorld(r)).exact == worldHash(full).exact);
}

} // namespace

void runWorldgenDeterminismTests() {
    testSameSeedSameWorld();
    testSameSeedSameStageHashes();
    testSeedChangesTheWorld();
    testStageHashesAreRecorded();
    testGoldenWorldHash();
    testProgressAndCancel();
}
