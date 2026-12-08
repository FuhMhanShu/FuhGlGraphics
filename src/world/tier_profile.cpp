#include <fuhglgraphics/world/tier_profile.hpp>

#include <algorithm>

namespace fuhglgraphics::world {

const char* hardwareTierName(HardwareTier t) {
    switch (t) {
        case HardwareTier::Low: return "low";
        case HardwareTier::Mid: return "mid";
        case HardwareTier::High: return "high";
    }
    return "?";
}

const char* textureCodecName(TextureCodec c) {
    switch (c) {
        case TextureCodec::Raw: return "raw";
        case TextureCodec::Bc: return "bc";
        case TextureCodec::Etc2: return "etc2";
        case TextureCodec::Astc: return "astc";
    }
    return "?";
}

HardwareTier detectHardwareTier(const fuhgl::gl::Version& v, const fuhgl::gl::Features& f) {
    if (!v.atLeast(3, 3)) return HardwareTier::Low;   // Pi 4 / Mesa V3D: GL 3.1, GLES 3.1
    if (v.atLeast(4, 3) && f.compute) return HardwareTier::High;
    return HardwareTier::Mid;
}

TextureCodec chooseTextureCodec(const fuhgl::gl::Features& f) {
    if (f.textureCompressionBc || f.textureCompressionS3tc) return TextureCodec::Bc;
    if (f.textureCompressionAstc) return TextureCodec::Astc;
    if (f.textureCompressionEtc2) return TextureCodec::Etc2;
    return TextureCodec::Raw;
}

TierProfile tierProfile(HardwareTier tier, const StreamParams& base) {
    TierProfile t;
    t.tier = tier;
    t.stream = base;
    StreamParams& s = t.stream;
    switch (tier) {
        case HardwareTier::Low:
            s.loadRadius = 90.f;
            s.unloadRadius = 120.f;
            s.workerThreads = 2;          // Pi 4 has 4 cores: GL thread + 2 builders + 1 spare
            s.uploadsPerFrame = 1;
            s.uploadBudgetMs = 2.f;       // 33 ms frame at 30 FPS, the GL thread has no slack
            s.uploadSliceBytes = 256u * 1024u;
            s.terrainLods = 4;
            s.terrainLodSteps = {0.6f, 1.2f, 2.2f};
            s.objectLods = 3;
            s.objectLodRatio = 0.3f;
            s.objectLodSteps = {0.5f, 1.2f};
            s.cacheBytes = 64u * 1024u * 1024u;
            t.decorDensity = 0.35f;
            t.maxTextureSize = 1024;
            for (float& d : s.drawDistance) if (d > 0.f) d *= 0.7f;
            break;
        case HardwareTier::Mid:
            s.loadRadius = 130.f;
            s.unloadRadius = 165.f;
            s.workerThreads = 3;
            s.uploadsPerFrame = 2;
            s.uploadBudgetMs = 3.f;
            s.uploadSliceBytes = 1024u * 1024u;
            s.cacheBytes = 256u * 1024u * 1024u;
            t.decorDensity = 0.7f;
            t.maxTextureSize = 2048;
            break;
        case HardwareTier::High:
            s.cacheBytes = 512u * 1024u * 1024u;
            t.decorDensity = 1.f;
            t.maxTextureSize = 4096;
            break;
    }
    if (s.unloadRadius < s.loadRadius) s.unloadRadius = s.loadRadius;
    return t;
}

procedural::WorldGenParams applyTierToWorldGen(const procedural::WorldGenParams& params, const TierProfile& profile) {
    procedural::WorldGenParams p = params;
    // Only the Life stage (clutter) and the scene-side grass hint are decorative. Everything a
    // gameplay stage reads (terrain, rivers, climate, settlements, roads, buildings, trees, bushes,
    // rocks) stays untouched — P10.
    const float d = std::clamp(profile.decorDensity, 0.f, 1.f);
    p.clutterCount = static_cast<int>(static_cast<float>(params.clutterCount) * d);
    p.grassBlades = static_cast<int>(static_cast<float>(params.grassBlades) * d);
    return p;
}

} // namespace fuhglgraphics::world
