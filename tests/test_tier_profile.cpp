// PI-5 (label "unit", CPU only): tier profiles scale decoration and streaming, never the gameplay
// world (principle P10). Pins: same per-stage hashes for Terrain..Vegetation on every tier,
// detection from version/features, texture codec choice.

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/world/tier_profile.hpp>

#include <fuhgl/gl/info.hpp>

namespace {

using namespace fuhglgraphics;
using namespace fuhglgraphics::world;
using procedural::WorldGenParams;
using procedural::WorldGenReport;
using procedural::WorldStage;

WorldGenParams baseParams() {
    WorldGenParams p;
    p.mode = WorldGenParams::Mode::Landscape;
    p.seed = 7u;
    p.worldSize = 120.f;
    p.terrainGrid = 65;
    p.waterLevel = 0.35f;
    p.treeCount = 40;
    p.bushCount = 25;
    p.clutterCount = 400;
    p.grassBlades = 4000;
    return p;
}

void testGameplayStagesAreTierIndependent() {
    const WorldGenParams base = baseParams();
    WorldGenReport ref;
    procedural::generateWorld(applyTierToWorldGen(base, tierProfile(HardwareTier::High)), &ref);
    CHECK(ref.stages.size() >= 5);
    for (HardwareTier t : {HardwareTier::Mid, HardwareTier::Low}) {
        WorldGenReport r;
        const auto w = procedural::generateWorld(applyTierToWorldGen(base, tierProfile(t)), &r);
        CHECK(r.stages.size() == ref.stages.size());
        for (std::size_t i = 0; i < r.stages.size() && i < ref.stages.size(); ++i) {
            if (r.stages[i].stage == WorldStage::Life) continue; // decoration: allowed to differ
            CHECK(r.stages[i].hash == ref.stages[i].hash);
        }
        CHECK(!w.trees.empty());
    }
    // the decoration really is thinner on Low (otherwise the test above proves nothing)
    const WorldGenParams low = applyTierToWorldGen(base, tierProfile(HardwareTier::Low));
    CHECK(low.clutterCount < base.clutterCount);
    CHECK(low.grassBlades < base.grassBlades);
    CHECK(low.treeCount == base.treeCount && low.bushCount == base.bushCount && low.rockCount == base.rockCount);
    const WorldGenParams high = applyTierToWorldGen(base, tierProfile(HardwareTier::High));
    CHECK(high.clutterCount == base.clutterCount && high.grassBlades == base.grassBlades);
}

void testProfilesAreOrdered() {
    const TierProfile lo = tierProfile(HardwareTier::Low), mid = tierProfile(HardwareTier::Mid),
                      hi = tierProfile(HardwareTier::High);
    CHECK(lo.stream.loadRadius < mid.stream.loadRadius && mid.stream.loadRadius < hi.stream.loadRadius);
    CHECK(lo.decorDensity < mid.decorDensity && mid.decorDensity < hi.decorDensity);
    CHECK(lo.maxTextureSize < mid.maxTextureSize && mid.maxTextureSize < hi.maxTextureSize);
    CHECK(lo.stream.uploadBudgetMs > 0.f); // Low never uploads whole chunks in one frame
    for (const TierProfile* t : {&lo, &mid, &hi}) CHECK(t->stream.unloadRadius >= t->stream.loadRadius);
    // the app's own fields survive
    StreamParams b;
    b.chunksPerSide = 12;
    b.includeBuildingInteriors = true;
    const TierProfile custom = tierProfile(HardwareTier::Low, b);
    CHECK(custom.stream.chunksPerSide == 12 && custom.stream.includeBuildingInteriors);
}

void testDetectionAndCodec() {
    using fuhgl::gl::Features;
    using fuhgl::gl::Version;
    Features none;
    CHECK(detectHardwareTier(Version{3, 1}, none) == HardwareTier::Low);
    CHECK(detectHardwareTier(Version{3, 3}, none) == HardwareTier::Mid);
    CHECK(detectHardwareTier(Version{4, 2}, none) == HardwareTier::Mid);
    Features compute;
    compute.compute = true;
    CHECK(detectHardwareTier(Version{4, 3}, compute) == HardwareTier::High);
    CHECK(detectHardwareTier(Version{4, 6}, none) == HardwareTier::Mid); // 4.3+ without compute

    Features f;
    CHECK(chooseTextureCodec(f) == TextureCodec::Raw);
    f.textureCompressionEtc2 = true;
    CHECK(chooseTextureCodec(f) == TextureCodec::Etc2);
    f.textureCompressionAstc = true;
    CHECK(chooseTextureCodec(f) == TextureCodec::Astc);
    f.textureCompressionBc = true;
    CHECK(chooseTextureCodec(f) == TextureCodec::Bc);
}

} // namespace

void runTierProfileTests() {
    testGameplayStagesAreTierIndependent();
    testProfilesAreOrdered();
    testDetectionAndCodec();
}
