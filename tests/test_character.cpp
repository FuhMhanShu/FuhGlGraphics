// Unit tests for the character pipeline steps 1 + 2 (docs/world/characters.md): asset layout,
// shared-topology morph targets (body, face, expressions, zombie decay), SIMD vs. scalar vs.
// GPU-emulated morphing, joint regressor + retargeting, retargeted clips, zombie posture
// clips, creature assets, half floats and texture budgets; step 2: DQS vs. LBS (candy wrapper),
// vertex shader model == CPU DQS, pose drivers, corrective bake quality; step 3: procedural
// tiling maps + BC4/BC5/BC7 round trips, wrinkle masks / cavity / AO / translucency,
// material submeshes, uniform blocks, BRDF + iris refraction mirrors; step 4: SSSS kernel,
// separable pass (red scatters furthest, no bleeding across depth/normal/non-skin), LOD
// controller (hysteresis, vertex budget, screen-size feature gating).

#include "test_framework.hpp"

#include <fuhglgraphics/character/character_bake.hpp>
#include <fuhglgraphics/procedural/marching_cubes.hpp>
#include <fuhglgraphics/character/character_shading.hpp>
#include <fuhglgraphics/character/character_skinning.hpp>
#include <fuhglgraphics/character/character_ssss.hpp>
#include <fuhglgraphics/character/character_textures.hpp>

#include <algorithm>
#include <map>
#include <cmath>

namespace {

namespace ch = fuhglgraphics::character;
namespace pg = fuhglgraphics::procedural;
using fuhgl::math::Vec3;

ch::CharacterBakeOptions smallOptions() {
    ch::CharacterBakeOptions o;
    o.lodResolutions = {64, 40};
    o.lodDistances = {12.f, 1e9f};
    o.textureSize = 2048;
    o.clipFrames = 12;
    return o;
}

float maxY(const ch::MorphedMesh& m) { return *std::max_element(m.py.begin(), m.py.end()); }

void testHumanAsset(const ch::CharacterAsset& a) {
    CHECK(a.kind == ch::CharacterKind::Human);
    CHECK(a.lods.size() == 2);
    CHECK(a.lods[0].mesh.vertexCount > a.lods[1].mesh.vertexCount);
    CHECK((a.lods[0].features & ch::LodSsss) != 0);
    CHECK((a.lods[1].features & ch::LodSsss) == 0);       // >10 m: no SSSS ...
    CHECK((a.lods[1].features & ch::LodDetailNormals) == 0); // ... and no detail normals
    for (const char* n : {"Height", "Weight", "Thin", "Muscle", "Age", "Masculine", "Jaw", "BrowRidge",
                          "JawOpen", "SmileL", "SmileR", "Frown", "BrowRaise", "BlinkL", "BlinkR"})
        CHECK(a.findMorph(n) >= 0);
    CHECK(a.findClip("idle") >= 0 && a.findClip("walk") >= 0 && a.findClip("run") >= 0);
    CHECK(a.materials.find(ch::MaterialSlot::WrinkleNormal) != nullptr);
    CHECK(a.materials.find(ch::MaterialSlot::DetailNormal)->format == ch::TextureFormat::BC5);
    CHECK(a.materials.find(ch::MaterialSlot::IrisAlbedo)->format == ch::TextureFormat::BC7_sRGB);
    CHECK(a.materials.find(ch::MaterialSlot::IrisHeight)->format == ch::TextureFormat::BC4);

    const ch::MeshStreams& m = a.lods[0].mesh;
    bool weightsOk = true, tangentsOk = true;
    for (std::uint32_t v = 0; v < m.vertexCount; ++v) {
        std::uint32_t s = 0;
        for (int k = 0; k < 4; ++k) s += m.skin[v].weight[static_cast<std::size_t>(k)];
        if (s != 65535u) weightsOk = false;
        const Vec3 t{m.tangent[v].x, m.tangent[v].y, m.tangent[v].z};
        if (m.region[v] == ch::BodyRegion::Hair) continue; // strand direction, not surface tangent
        if (std::fabs(fuhgl::math::length(t) - 1.f) > 1e-3f || std::fabs(fuhgl::math::dot(t, m.normal(v))) > 1e-3f)
            tangentsOk = false;
    }
    CHECK(weightsOk);
    CHECK(tangentsOk);

    // expressions are sparse and stay on the head
    const int jaw = a.findMorph("JawOpen");
    const ch::MorphRange& jr = a.lods[0].morphs.ranges[static_cast<std::size_t>(jaw)];
    CHECK(jr.storage == ch::MorphStorage::Sparse);
    CHECK(jr.count > 0);
    const float neckY = a.skeleton.bindPos[static_cast<std::size_t>(a.skeleton.find("neck"))].y;
    bool onHead = true;
    for (std::uint32_t k = jr.offset; k < jr.offset + jr.count; ++k)
        if (m.py[a.lods[0].morphs.vertex[k]] < neckY - 0.08f) onHead = false;
    CHECK(onHead);
    CHECK(a.morphTargets[static_cast<std::size_t>(jaw)].wrinkleChannel == static_cast<std::int8_t>(ch::WrinkleChannel::ChinNeck));
    // body targets are dense
    CHECK(a.lods[0].morphs.ranges[static_cast<std::size_t>(a.findMorph("Height"))].storage == ch::MorphStorage::Dense);
}

void testEyeballs(const ch::CharacterAsset& a) {
    // eyeball spheres: rigid under body morphs (same delta for all their vertices)
    const ch::CharacterLod& lod = a.lods[0];
    const int h = a.findMorph("Height");
    std::vector<Vec3> d;
    const ch::MorphRange& r = lod.morphs.ranges[static_cast<std::size_t>(h)];
    const int eyeL = a.skeleton.find("eyeL");
    for (std::uint32_t k = r.offset; k < r.offset + r.count; ++k) {
        const std::uint32_t v = lod.morphs.vertex[k];
        if (lod.mesh.region[v] == ch::BodyRegion::Eye && lod.mesh.skin[v].joint[0] == eyeL && lod.mesh.skin[v].weight[0] == 65535)
            d.push_back(Vec3{lod.morphs.dpx[k], lod.morphs.dpy[k], lod.morphs.dpz[k]});
    }
    CHECK(d.size() > 30);
    // eyeball triangles face outward (an inward winding gets back-face culled)
    const Vec3 ecen = a.skeleton.bindPos[static_cast<std::size_t>(eyeL)];
    int outward = 0, inward = 0;
    for (std::size_t k = 0; k + 2 < lod.mesh.indices.size(); k += 3) {
        const std::uint32_t i0 = lod.mesh.indices[k], i1 = lod.mesh.indices[k + 1], i2 = lod.mesh.indices[k + 2];
        if (lod.mesh.region[i0] != ch::BodyRegion::Eye || lod.mesh.skin[i0].joint[0] != eyeL) continue;
        const Vec3 p0 = lod.mesh.position(i0);
        const Vec3 nrm = fuhgl::math::cross(lod.mesh.position(i1) - p0, lod.mesh.position(i2) - p0);
        if (fuhgl::math::length(nrm) < 1e-12f) continue;
        (fuhgl::math::dot(nrm, p0 - ecen) > 0.f ? outward : inward) += 1;
    }
    CHECK(outward > 20 && inward == 0);
    float spread = 0.f;
    for (const Vec3& x : d) spread = std::fmax(spread, fuhgl::math::length(x - d.front()));
    CHECK(spread < 1e-5f);
    CHECK(!d.empty() && d.front().y > 0.05f); // taller -> eyes move up
}

void testMorphing(const ch::CharacterAsset& a) {
    const ch::CharacterLod& lod = a.lods[0];
    const std::size_t nt = a.morphTargets.size();
    std::vector<float> w(nt, 0.f);
    ch::MorphedMesh base, m1, ref, gpu;
    ch::applyMorphs(lod, ch::gatherActiveMorphs(a.morphTargets, w), base);
    float err0 = 0.f;
    for (std::uint32_t v = 0; v < lod.mesh.vertexCount; ++v)
        err0 = std::fmax(err0, std::fabs(base.px[v] - lod.mesh.px[v]) + std::fabs(base.py[v] - lod.mesh.py[v]));
    CHECK(err0 == 0.f);

    // taller with "Height" (~10 %), linear in the weight
    const int h = a.findMorph("Height");
    w[static_cast<std::size_t>(h)] = 1.f;
    ch::applyMorphs(lod, ch::gatherActiveMorphs(a.morphTargets, w), m1);
    const float y0 = maxY(base), y1 = maxY(m1);
    CHECK(y1 > y0 * 1.06f && y1 < y0 * 1.14f);
    w[static_cast<std::size_t>(h)] = 0.5f;
    ch::MorphedMesh half;
    ch::applyMorphs(lod, ch::gatherActiveMorphs(a.morphTargets, w), half);
    std::uint32_t probe = lod.mesh.vertexCount / 3;
    CHECK_NEAR(half.py[probe], 0.5f * (base.py[probe] + m1.py[probe]), 1e-5);

    // mixed weights: SIMD == scalar reference == GPU emulation (half precision)
    w.assign(nt, 0.f);
    w[static_cast<std::size_t>(a.findMorph("Weight"))] = 0.7f;
    w[static_cast<std::size_t>(a.findMorph("Age"))] = 0.4f;
    w[static_cast<std::size_t>(a.findMorph("SmileL"))] = 1.f;
    w[static_cast<std::size_t>(a.findMorph("BlinkR"))] = 0.8f;
    w[static_cast<std::size_t>(a.findMorph("Height"))] = 5.f; // clamped to maxWeight 1
    const auto act = ch::gatherActiveMorphs(a.morphTargets, w);
    CHECK(act.size() == 5);
    ch::applyMorphs(lod, act, m1);
    ch::applyMorphsReference(lod, act, ref);
    std::vector<float> wc(nt, 0.f);
    for (const ch::ActiveMorph& am : act) wc[am.target] = am.weight;
    const ch::GpuMorphBuffers gb = ch::packMorphsForGpu(lod, static_cast<std::uint32_t>(nt));
    ch::emulateGpuMorph(gb, wc, gpu);
    float eSimd = 0.f, eGpu = 0.f, eN = 0.f;
    for (std::uint32_t v = 0; v < lod.mesh.vertexCount; ++v) {
        eSimd = std::fmax(eSimd, std::fabs(m1.px[v] - ref.px[v]) + std::fabs(m1.py[v] - ref.py[v]) + std::fabs(m1.pz[v] - ref.pz[v]));
        eGpu = std::fmax(eGpu, std::fabs(m1.px[v] - gpu.px[v]) + std::fabs(m1.py[v] - gpu.py[v]) + std::fabs(m1.pz[v] - gpu.pz[v]));
        eN = std::fmax(eN, std::fabs(fuhgl::math::length(Vec3{m1.nx[v], m1.ny[v], m1.nz[v]}) - 1.f));
    }
    CHECK(eSimd == 0.f); // every SIMD path (AVX2, SSE2, NEON) is bit-identical to the scalar reference
    CHECK(eGpu < 1e-3f);
    CHECK(eN < 1e-4f);
    CHECK(gb.byteSize() > 0);
    CHECK(std::string(ch::morphComputeShaderGlsl()).find("unpackHalf2x16") != std::string::npos);

    // ranges are independent (job system split)
    ch::MorphedMesh split;
    split.resize(lod.mesh.vertexCount);
    const std::uint32_t mid = lod.mesh.vertexCount / 2;
    ch::applyMorphsRange(lod, act, mid, lod.mesh.vertexCount, split);
    ch::applyMorphsRange(lod, act, 0, mid, split);
    float eSplit = 0.f;
    for (std::uint32_t v = 0; v < lod.mesh.vertexCount; ++v) eSplit = std::fmax(eSplit, std::fabs(split.py[v] - m1.py[v]));
    CHECK(eSplit == 0.f);
}

void testRetargeting(const ch::CharacterAsset& a, const pg::HumanTraits& traits, unsigned seed) {
    const ch::CharacterLod& lod = a.lods[0];
    // regressor reproduces the bind joints exactly
    std::vector<Vec3> j;
    ch::regressJoints(a.regressor, lod.mesh.px.data(), lod.mesh.py.data(), lod.mesh.pz.data(), j);
    float e = 0.f;
    for (std::size_t i = 0; i < j.size(); ++i) e = std::fmax(e, fuhgl::math::length(j[i] - a.skeleton.bindPos[i]));
    CHECK(e < 1e-4f);
    // The internal jaw pivot is surrounded by densely sampled facial skin.
    // Its regression must not rely on extreme, cancelling float weights.
    const int jaw = a.skeleton.find("jawHinge");
    CHECK(jaw >= 0);
    if (jaw >= 0) {
        double weightMagnitude = 0.0;
        for (std::uint32_t k = a.regressor.offset[jaw]; k < a.regressor.offset[jaw + 1]; ++k)
            weightMagnitude += std::fabs(a.regressor.weight[k]);
        CHECK(weightMagnitude <= 64.0);
        CHECK(fuhgl::math::length(j[jaw] - a.skeleton.bindPos[jaw]) < 1e-5f);
    }

    // linear shortcut == regressor applied to the morphed mesh
    std::vector<float> w(a.morphTargets.size(), 0.f);
    w[static_cast<std::size_t>(a.findMorph("Height"))] = 1.f;
    w[static_cast<std::size_t>(a.findMorph("Weight"))] = 0.6f;
    const auto act = ch::gatherActiveMorphs(a.morphTargets, w);
    ch::MorphedMesh m;
    ch::applyMorphs(lod, act, m);
    ch::SkeletonData rs;
    ch::retargetSkeleton(a, act, rs);
    ch::regressJoints(a.regressor, m.px.data(), m.py.data(), m.pz.data(), j);
    e = 0.f;
    for (std::size_t i = 0; i < j.size(); ++i) e = std::fmax(e, fuhgl::math::length(j[i] - rs.bindPos[i]));
    CHECK(e < 1e-4f);

    // regressed joints track the true skeleton of the taller blueprint
    w.assign(a.morphTargets.size(), 0.f);
    w[static_cast<std::size_t>(a.findMorph("Height"))] = 1.f;
    ch::retargetSkeleton(a, ch::gatherActiveMorphs(a.morphTargets, w), rs);
    pg::HumanTraits tall = traits;
    tall.heightScale *= 1.10f;
    pg::HumanBlueprint bp = pg::deriveHumanBlueprint(tall, seed);
    bp.hair = pg::deriveHumanBlueprint(traits, seed).hair;
    bp.strandHair = true;
    const pg::Skeleton ts = pg::buildHumanSkeleton(bp);
    for (const char* n : {"kneeL", "hipR", "shoulderL", "elbowR", "head"}) {
        int ti = -1;
        for (std::size_t i = 0; i < ts.nodes.size(); ++i)
            if (ts.nodes[i].name == n) ti = static_cast<int>(i);
        const int ai = rs.find(n);
        CHECK(ti >= 0 && ai >= 0);
        if (ti >= 0 && ai >= 0) CHECK(fuhgl::math::length(ts.worldPos(ti) - rs.bindPos[static_cast<std::size_t>(ai)]) < 0.04f);
    }
    // inverse bind of the retargeted skeleton undoes the bind position
    const Vec3 kb = rs.bindPos[static_cast<std::size_t>(rs.find("kneeL"))];
    const ch::DualQuat idq = rs.inverseBindDQ[static_cast<std::size_t>(rs.find("kneeL"))];
    CHECK(fuhgl::math::length(idq.transformPoint(kb)) < 1e-5f);

    // bind pose palette = identity: LBS of the morphed mesh keeps it unchanged
    ch::JointPose bindPose;
    bindPose.pos = rs.bindPos;
    bindPose.rot.assign(rs.jointCount(), fuhgl::math::Quat{});
    std::vector<fuhgl::math::Mat4> pal;
    std::vector<ch::DualQuat> dqs;
    ch::skinningPalette(rs, bindPose, pal, &dqs);
    ch::MorphedMesh sk;
    ch::applyMorphs(lod, ch::gatherActiveMorphs(a.morphTargets, w), m);
    ch::skinMorphedLbs(lod.mesh, m, pal, sk);
    e = 0.f;
    for (std::uint32_t v = 0; v < m.vertexCount; ++v) e = std::fmax(e, std::fabs(sk.py[v] - m.py[v]));
    CHECK(e < 1e-4f);
    CHECK(dqs.size() == rs.jointCount());

    // retargeted walk: bone lengths follow the morphed skeleton
    const ch::CharacterClip& walk = a.clips[static_cast<std::size_t>(a.findClip("walk"))];
    ch::JointPose pose;
    ch::sampleRetargetedClip(a.skeleton, rs, walk, 0.37f * walk.clip.duration, pose);
    const int hip = rs.find("hipL"), knee = rs.find("kneeL");
    const float boneRest = fuhgl::math::length(rs.bindLocal[static_cast<std::size_t>(knee)]);
    const float bonePose = fuhgl::math::length(pose.pos[static_cast<std::size_t>(knee)] - pose.pos[static_cast<std::size_t>(hip)]);
    CHECK_NEAR(bonePose, boneRest, 0.01f * boneRest + 1e-4f);
}

float meanDistTo(const ch::MorphedMesh& m, const std::vector<std::uint32_t>& vs, const Vec3& c) {
    double s = 0.0;
    for (std::uint32_t v : vs) s += fuhgl::math::length(Vec3{m.px[v], m.py[v], m.pz[v]} - c);
    return vs.empty() ? 0.f : static_cast<float>(s / vs.size());
}

void testSkinning(const ch::CharacterAsset& a, const pg::HumanTraits& traits, unsigned seed) {
    const ch::CharacterLod& lod = a.lods[0];
    const ch::SkeletonData& sk = a.skeleton;
    std::vector<float> w(a.morphTargets.size(), 0.f);
    ch::MorphedMesh rest;
    ch::applyMorphs(lod, ch::gatherActiveMorphs(a.morphTargets, w), rest);

    // drivers + corrective targets exist; correctives only on PSD LODs, never move joints
    CHECK(a.poseDrivers.size() == 10);
    for (const ch::PoseDriver& d : a.poseDrivers) {
        CHECK(a.morphTargets[d.target].category == ch::MorphCategory::Corrective);
        CHECK(d.dotStart < d.dotFull);
        for (std::size_t j = 0; j < sk.jointCount(); ++j) CHECK(fuhgl::math::length(a.jointDelta(d.target, j)) == 0.f);
        CHECK(lod.morphs.ranges[d.target].count > 0);
    }

    // rest pose: DQS == identity
    ch::JointPose pose;
    std::vector<fuhgl::math::Mat4> mats;
    std::vector<ch::DualQuat> dqs;
    ch::driverPose(sk, a.poseDrivers[0], 0.f, pose);
    ch::skinningPalette(sk, pose, mats, &dqs);
    ch::MorphedMesh out;
    ch::skinDqsCpu(lod.mesh, rest, dqs, out);
    float e = 0.f;
    for (std::uint32_t v = 0; v < rest.vertexCount; ++v) e = std::fmax(e, std::fabs(out.px[v] - rest.px[v]) + std::fabs(out.py[v] - rest.py[v]));
    CHECK(e < 1e-5f);
    std::vector<float> dw;
    ch::evaluatePoseDrivers(a.poseDrivers, sk, dqs, dw);
    float maxW = 0.f;
    for (float x : dw) maxW = std::fmax(maxW, x);
    CHECK(maxW < 1e-4f);

    // drivers: 0 at rest, ~1 at the sculpted pose, monotone in between; only their own
    for (std::size_t i = 0; i < a.poseDrivers.size(); ++i) {
        ch::driverPose(sk, a.poseDrivers[i], 1.f, pose);
        ch::skinningPalette(sk, pose, mats, &dqs);
        ch::evaluatePoseDrivers(a.poseDrivers, sk, dqs, dw);
        CHECK(dw[i] > 0.99f);
        ch::driverPose(sk, a.poseDrivers[i], 0.5f, pose);
        ch::skinningPalette(sk, pose, mats, &dqs);
        std::vector<float> dh;
        ch::evaluatePoseDrivers(a.poseDrivers, sk, dqs, dh);
        CHECK(dh[i] > 0.05f && dh[i] < 0.95f);
    }
    CHECK(ch::packPoseDriversForGpu(a.poseDrivers, sk).size() == a.poseDrivers.size() * 16u);

    // candy wrapper: twist the forearm 150 deg around its bone; LBS collapses the elbow,
    // DQS keeps the radius
    const int elbow = sk.find("elbowL");
    ch::PoseDriver twist;
    twist.joint = static_cast<std::int16_t>(elbow);
    const Vec3 boneDir = fuhgl::math::normalize(sk.bindLocal[static_cast<std::size_t>(sk.primaryChild[static_cast<std::size_t>(elbow)])]);
    twist.localRotation = fuhgl::math::fromAxisAngle(2.6f, boneDir);
    ch::driverPose(sk, twist, 1.f, pose);
    ch::skinningPalette(sk, pose, mats, &dqs);
    std::vector<std::uint32_t> mixed;
    const int shoulder = sk.find("shoulderL");
    for (std::uint32_t v = 0; v < lod.mesh.vertexCount; ++v) {
        float we = 0.f, ws = 0.f;
        for (int k = 0; k < 4; ++k) {
            if (lod.mesh.skin[v].joint[static_cast<std::size_t>(k)] == elbow) we += lod.mesh.skin[v].weightF(k);
            if (lod.mesh.skin[v].joint[static_cast<std::size_t>(k)] == shoulder) ws += lod.mesh.skin[v].weightF(k);
        }
        if (we > 0.3f && ws > 0.3f) mixed.push_back(v);
    }
    CHECK(mixed.size() > 5);
    ch::MorphedMesh dqsOut, lbsOut;
    ch::emulateSkinVertexShader(lod.mesh, rest, nullptr, {}, dqs, ch::SkinDqs, dqsOut);
    ch::emulateSkinVertexShader(lod.mesh, rest, nullptr, {}, dqs, 0u, lbsOut);
    const Vec3 ej = sk.bindPos[static_cast<std::size_t>(elbow)];
    const float rRest = meanDistTo(rest, mixed, ej), rDqs = meanDistTo(dqsOut, mixed, ej), rLbs = meanDistTo(lbsOut, mixed, ej);
    CHECK(rDqs > 0.97f * rRest);
    CHECK(rLbs < 0.9f * rDqs);
    // the LBS path of the VS model equals the matrix-palette LBS
    ch::MorphedMesh lbsRef;
    ch::skinMorphedLbs(lod.mesh, rest, mats, lbsRef);
    e = 0.f;
    for (std::uint32_t v = 0; v < rest.vertexCount; ++v) e = std::fmax(e, std::fabs(lbsRef.py[v] - lbsOut.py[v]) + std::fabs(lbsRef.px[v] - lbsOut.px[v]));
    CHECK(e < 1e-4f);

    // corrective quality: knee flexed to the sculpted pose — with PSD the skin lies closer
    // to the volume-preserving posed anatomy surface than plain DQS
    pg::HumanBlueprint bp = pg::deriveHumanBlueprint(traits, seed);
    bp.strandHair = true; // the asset uses strand hair (scalp layer instead of the hair cap)
    const pg::Skeleton baseSkel = pg::buildHumanSkeleton(bp);
    const pg::Anatomy an = pg::deriveHumanAnatomy(bp);
    const ch::GpuCorrectiveBuffers cb = ch::packCorrectivesForGpu(a, 0);
    CHECK(cb.entryCount() > 0);
    for (const char* dn : {"kneeL_flex", "elbowR_flex"}) {
        std::size_t di = 0;
        while (di < a.poseDrivers.size() && a.poseDrivers[di].name != dn) ++di;
        CHECK(di < a.poseDrivers.size());
        if (di >= a.poseDrivers.size()) continue;
        const ch::PoseDriver& d = a.poseDrivers[di];
        ch::driverPose(sk, d, 1.f, pose);
        ch::skinningPalette(sk, pose, mats, &dqs);
        ch::evaluatePoseDrivers(a.poseDrivers, sk, dqs, dw);
        ch::MorphedMesh plain, psd;
        ch::emulateSkinVertexShader(lod.mesh, rest, &cb, dw, dqs, ch::SkinDqs, plain);
        std::vector<float> zero(dw.size(), 0.f);
        ch::emulateSkinVertexShader(lod.mesh, rest, &cb, zero, dqs, ch::SkinDqs | ch::SkinPsd, psd);
        e = 0.f; // PSD with zero weights == plain DQS
        for (std::uint32_t v = 0; v < rest.vertexCount; ++v) e = std::fmax(e, std::fabs(psd.py[v] - plain.py[v]));
        CHECK(e < 1e-5f);
        ch::emulateSkinVertexShader(lod.mesh, rest, &cb, dw, dqs, ch::SkinDqs | ch::SkinPsd, psd);
        const pg::Skeleton posed = pg::applyPose(baseSkel, pose.pos);
        const pg::AnatomyField field(posed, an);
        const ch::MorphRange& r = lod.morphs.ranges[d.target];
        double ePlain = 0.0, ePsd = 0.0;
        for (std::uint32_t k = r.offset; k < r.offset + r.count; ++k) {
            const std::uint32_t v = lod.morphs.vertex[k];
            ePlain += std::fabs(field(Vec3{plain.px[v], plain.py[v], plain.pz[v]}));
            ePsd += std::fabs(field(Vec3{psd.px[v], psd.py[v], psd.pz[v]}));
        }
        if (std::string(dn) == "kneeL_flex") CHECK(ePsd < 0.7 * ePlain);
        CHECK(ePlain > 0.0);
        if (std::string(dn) == "elbowR_flex") { // biceps bulge pushes the upper arm front outward
            bool bulge = false;
            for (std::uint32_t k = r.offset; k < r.offset + r.count; ++k) {
                const std::uint32_t v = lod.morphs.vertex[k];
                const float dn2 = lod.morphs.dpx[k] * lod.mesh.nx[v] + lod.morphs.dpy[k] * lod.mesh.ny[v] + lod.morphs.dpz[k] * lod.mesh.nz[v];
                if (dn2 > 0.004f && lod.mesh.nz[v] > 0.5f) bulge = true;
            }
            CHECK(bulge);
        }
    }

    // body morphs for the compute pass exclude the correctives
    const ch::GpuMorphBuffers body = ch::packBodyMorphsForGpu(a, 0);
    bool noCorr = true;
    for (std::size_t k = 0; k < body.entryCount(); ++k)
        if (a.morphTargets[body.entries[k * 4 + 3]].category == ch::MorphCategory::Corrective) noCorr = false;
    CHECK(noCorr);
    CHECK(ch::packSkinVertices(lod.mesh).size() == lod.mesh.vertexCount);
    const std::string vs = ch::skinVertexShaderGlsl();
    CHECK(vs.find("dqTransform") != std::string::npos && vs.find("cWeights") != std::string::npos);
}

float unpack8(std::uint32_t v, int c) { return static_cast<float>((v >> (8 * c)) & 0xFFu) / 255.f; }

void testShadingData(const ch::CharacterAsset& a) {
    const ch::MeshStreams& m = a.lods[0].mesh;
    const ch::SkeletonData& sk = a.skeleton;
    const float neckY = sk.bindPos[static_cast<std::size_t>(sk.find("neck"))].y;
    const Vec3 browMid = (sk.bindPos[static_cast<std::size_t>(sk.find("browL"))] + sk.bindPos[static_cast<std::size_t>(sk.find("browR"))]) * 0.5f;
    float foreheadMax = 0.f, belowNeck = 0.f, cavMax = 0.f, crowL = 0.f;
    double aoHead = 0.0, aoCrotch = 0.0;
    int nHead = 0, nCrotch = 0;
    const Vec3 hipL = sk.bindPos[static_cast<std::size_t>(sk.find("hipL"))], hipR = sk.bindPos[static_cast<std::size_t>(sk.find("hipR"))];
    const Vec3 crotch = (hipL + hipR) * 0.5f - Vec3{0.f, 0.06f, 0.f};
    const Vec3 headTop = sk.bindPos[static_cast<std::size_t>(sk.find("head"))] + Vec3{0.f, 0.1f, 0.f};
    for (std::uint32_t v = 0; v < m.vertexCount; ++v) {
        const Vec3 p = m.position(v);
        const float f = unpack8(m.wrinkleMask0[v], 0);
        if (p.y > browMid.y) foreheadMax = std::fmax(foreheadMax, f);
        float any = 0.f;
        for (int c = 0; c < 4; ++c) any = std::fmax(any, std::fmax(unpack8(m.wrinkleMask0[v], c), unpack8(m.wrinkleMask1[v], c)));
        if (p.y < neckY - 0.1f) belowNeck = std::fmax(belowNeck, any);
        crowL = std::fmax(crowL, unpack8(m.wrinkleMask1[v], 0));
        cavMax = std::fmax(cavMax, unpack8(m.surface[v], 0));
        const float ao = unpack8(m.surface[v], 1);
        if (fuhgl::math::length(p - headTop) < 0.08f) { aoHead += ao; ++nHead; }
        if (fuhgl::math::length(p - crotch) < 0.08f) { aoCrotch += ao; ++nCrotch; }
    }
    CHECK(foreheadMax > 0.8f);
    CHECK(crowL > 0.3f);
    CHECK(belowNeck == 0.f);
    CHECK(cavMax <= 1.f);
    CHECK(nHead > 0 && nCrotch > 0);
    if (nHead > 0 && nCrotch > 0) CHECK(aoCrotch / nCrotch < aoHead / nHead - 0.1); // occluded between the legs
    // translucency: ears glow, the chest does not
    const Vec3 ear = sk.bindPos[static_cast<std::size_t>(sk.find("earL"))], chest = sk.bindPos[0];
    float tEar = 0.f;
    double tChest = 0.0;
    int nChest = 0;
    for (std::uint32_t v = 0; v < m.vertexCount; ++v) {
        const float t = unpack8(m.surface[v], 2);
        if (fuhgl::math::length(m.position(v) - ear) < 0.03f) tEar = std::fmax(tEar, t);
        if (fuhgl::math::length(m.position(v) - chest) < 0.25f) { tChest += t; ++nChest; }
    }
    CHECK(tEar > 0.5f);
    CHECK(nChest > 0 && tChest / nChest < 0.2);
    // eye geometry + submeshes
    CHECK(fuhgl::math::length(a.materials.eye.centerL - sk.bindPos[static_cast<std::size_t>(sk.find("eyeL"))]) < 1e-5f);
    const ch::MaterialSubmeshes sm = ch::splitByMaterial(m);
    CHECK(sm.eyeCount >= 2u * 3u * 96u && sm.skinCount > sm.eyeCount); // two eyeball spheres
    CHECK(sm.indices.size() == m.indices.size());
    CHECK(ch::packSurfaceVertices(m).size() == m.vertexCount);
    // uniforms
    std::vector<float> w(a.morphTargets.size(), 0.f);
    w[static_cast<std::size_t>(a.findMorph("SmileL"))] = 0.7f;
    w[static_cast<std::size_t>(a.findMorph("BrowRaise"))] = 1.f;
    const auto ww = ch::wrinkleWeights(a, w);
    CHECK_NEAR(ww[static_cast<std::size_t>(ch::WrinkleChannel::NasolabialL)], 0.7f, 1e-6);
    CHECK_NEAR(ww[static_cast<std::size_t>(ch::WrinkleChannel::Forehead)], 1.f, 1e-6);
    CHECK(ww[static_cast<std::size_t>(ch::WrinkleChannel::Glabella)] == 0.f);
    const ch::SkinUbo su = ch::makeSkinUbo(a, ww);
    CHECK_NEAR(su.wrinkleWeights[2], 0.7f, 1e-6);
    CHECK_NEAR(su.lobes[3], 0.028f, 1e-6);
    const ch::EyeUbo eu = ch::makeEyeUbo(a);
    CHECK_NEAR(eu.centerL[3], a.materials.eye.eyeRadius, 1e-7);
    const ch::LightsUbo lu = ch::makeLightsUbo({0.f, 1.6f, 2.f}, {0.4f, 0.5f, 0.6f}, {0.2f, 0.18f, 0.15f},
                                               {ch::CharacterLight{}, ch::CharacterLight{false, {1.f, 2.f, 1.f}, {5.f, 5.f, 5.f}, 8.f}});
    CHECK(lu.lightCount[0] == 2 && lu.lightPosType[1][3] == 1.f);
    // permutations
    CHECK(ch::skinFragmentShaderGlsl(0xFFu).find("#define FEATURE_SSS") != std::string::npos);
    CHECK(ch::skinFragmentShaderGlsl(ch::LodDqs).find("#define FEATURE") == std::string::npos);
    CHECK(ch::eyeFragmentShaderGlsl(ch::LodEyePom).find("#define FEATURE_EYE_POM") != std::string::npos);
}

void testBrdfMirrors() {
    // dual lobe: mix 0 == single broad lobe; the oily lobe sharpens the highlight peak
    CHECK_NEAR(ch::dualLobeSpecular(0.7f, 0.6f, 0.9f, 0.48f, 0.22f, 0.f),
               ch::ggxDistribution(0.9f, 0.48f) * ch::smithVisibility(0.7f, 0.6f, 0.48f), 1e-6);
    CHECK(ch::dualLobeSpecular(0.8f, 0.8f, 1.f, 0.48f, 0.22f, 0.15f) > ch::dualLobeSpecular(0.8f, 0.8f, 1.f, 0.48f, 0.22f, 0.f));
    // energy: directional albedo of the specular lobe (F = 1) stays <= 1
    const Vec3 V{std::sqrt(1.f - 0.49f), 0.f, 0.7f};
    double e = 0.0;
    const int N = 200;
    for (int i = 0; i < N; ++i)
        for (int j = 0; j < 2 * N; ++j) {
            const float th = (static_cast<float>(i) + 0.5f) / N * 1.5707963f;
            const float ph = (static_cast<float>(j) + 0.5f) / (2 * N) * 6.2831853f;
            const Vec3 L{std::sin(th) * std::cos(ph), std::sin(th) * std::sin(ph), std::cos(th)};
            const Vec3 H = fuhgl::math::normalize(L + V);
            const float s = ch::dualLobeSpecular(V.z, L.z, H.z, 0.48f, 0.22f, 0.15f);
            e += s * L.z * std::sin(th) * (1.5707963 / N) * (6.2831853 / (2 * N));
        }
    CHECK(e > 0.3 && e < 1.01);
    // detail fade by distance and mip level
    CHECK_NEAR(ch::detailFade(1.f, 0.f, 2.f, 10.f), 1.f, 1e-6);
    CHECK(ch::detailFade(12.f, 0.f, 2.f, 10.f) == 0.f);
    CHECK(ch::detailFade(1.f, 7.f, 2.f, 10.f) == 0.f);
    // iris: straight view -> centre; oblique view -> parallax shift, smaller with refraction
    fuhgl::math::Vec2 uv;
    CHECK(ch::irisUv({0.f, 0.f, 1.f}, {0.f, 0.f, 1.f}, 0.5f, 1.376f, 0.05f, uv));
    CHECK_NEAR(uv.x, 0.5f, 1e-5);
    CHECK_NEAR(uv.y, 0.5f, 1e-5);
    fuhgl::math::Vec2 uvRefr, uvAir;
    const Vec3 view = fuhgl::math::normalize(Vec3{0.8f, 0.f, 1.f});
    ch::irisUv({0.1f, 0.f, std::sqrt(0.99f)}, view, 0.5f, 1.376f, 0.05f, uvRefr);
    ch::irisUv({0.1f, 0.f, std::sqrt(0.99f)}, view, 0.5f, 1.f, 0.05f, uvAir);
    const float straight = 0.1f / 1.f + 0.5f;
    CHECK(uvRefr.x < straight && uvAir.x < uvRefr.x);
    CHECK(!ch::irisUv({0.9f, 0.f, 0.43f}, view, 0.5f, 1.376f, 0.05f, uv)); // sclera
}

void testTextures(const ch::CharacterAsset& a) {
    const ch::TextureImage dn = ch::generateDetailNormalMap(128, 3u);
    // tiles seamlessly: the wrap-around step is like any interior step
    double seam = 0.0, inner = 0.0;
    for (std::uint32_t y = 0; y < 128; ++y)
        for (std::uint32_t c = 0; c < 2; ++c) {
            seam += std::fabs(dn.at(127, y, c) - dn.at(0, y, c));
            inner += std::fabs(dn.at(63, y, c) - dn.at(64, y, c));
        }
    CHECK(seam < 2.0 * inner + 1.0);
    float tilt = 0.f;
    for (std::size_t i = 0; i < dn.texels.size(); i += 2) {
        const float x = dn.texels[i] * 2.f - 1.f, y = dn.texels[i + 1] * 2.f - 1.f;
        CHECK(x * x + y * y <= 1.0001f);
        tilt = std::fmax(tilt, std::sqrt(x * x + y * y));
    }
    CHECK(tilt > 0.2f); // visible relief
    const ch::TextureImage wn = ch::generateWrinkleNormalMap(128, 3u);
    const ch::TextureImage iris = ch::generateIrisAlbedo(128, a.materials.eye, 3u);
    const ch::TextureImage ih = ch::generateIrisHeight(64, a.materials.eye, 3u);
    CHECK(iris.at(64, 64, 0) < 0.12f && iris.at(64, 64, 3) > 0.99f); // black pupil (sRGB)
    CHECK(iris.at(2, 2, 3) < 0.01f);                                 // outside the limbus
    CHECK(ih.at(32, 32, 0) < 0.1f && ih.at(32, 50, 0) > 0.4f);        // pupil hole vs iris
    // block compression round trips
    CHECK(ch::psnr(dn, ch::decodeBC5(ch::encodeBC5(dn), 128, 128), 2) > 34.f);
    CHECK(ch::psnr(wn, ch::decodeBC5(ch::encodeBC5(wn), 128, 128), 2) > 34.f);
    CHECK(ch::psnr(ih, ch::decodeBC4(ch::encodeBC4(ih, 0), 64, 64), 1) > 34.f);
    CHECK(ch::psnr(iris, ch::decodeBC7(ch::encodeBC7(iris), 128, 128), 4) > 30.f);
    // payloads: sizes match the streaming budget, full mip chain
    const std::vector<ch::TexturePayload> pays = ch::bakeCharacterTextures(a);
    CHECK(pays.size() == 4);
    for (const ch::TexturePayload& p : pays) {
        CHECK(p.mips.size() == p.desc.mipCount);
        CHECK(p.bytes() == ch::textureBytes(p.desc));
    }
}

void testSsss() {
    const Vec3 strength{0.48f, 0.41f, 0.28f}, falloff{1.f, 0.37f, 0.3f};
    for (int n : {17, 25}) {
        const ch::SsssKernel k = ch::computeSsssKernel(n, strength, falloff);
        CHECK(static_cast<int>(k.samples.size()) == n);
        CHECK(k.samples[0].w == 0.f); // center first
        Vec3 sum{0.f, 0.f, 0.f}, var{0.f, 0.f, 0.f};
        for (const fuhgl::math::Vec4& s : k.samples) {
            sum += Vec3{s.x, s.y, s.z};
            var += Vec3{s.x, s.y, s.z} * (s.w * s.w);
        }
        CHECK_NEAR(sum.x, 1.f, 1e-4);
        CHECK_NEAR(sum.y, 1.f, 1e-4);
        CHECK_NEAR(sum.z, 1.f, 1e-4);
        CHECK(var.x > var.y && var.y > var.z); // red scatters furthest
        float maxOff = 0.f;
        for (std::size_t i = 1; i < k.samples.size(); ++i) maxOff = std::fmax(maxOff, std::fabs(k.samples[i].w));
        CHECK_NEAR(maxOff, n > 20 ? 3.f : 2.f, 1e-5);
    }
    CHECK(ch::ssssFragmentShaderGlsl(25).find("#define SSSS_N 25") != std::string::npos);

    // separable pass on a synthetic image: a lit stripe on a flat skin plane next to a
    // non-skin region and a depth step
    const int W = 64, H = 8;
    std::vector<fuhgl::math::Vec4> img(W * H, fuhgl::math::Vec4{0.1f, 0.1f, 0.1f, 0.5f});
    std::vector<float> depth(W * H, 1.f);
    std::vector<Vec3> nrm(W * H, Vec3{0.f, 0.f, 1.f});
    for (int y = 0; y < H; ++y) {
        img[static_cast<std::size_t>(y * W + 20)] = fuhgl::math::Vec4{1.f, 1.f, 1.f, 0.5f}; // lit line
        for (int x = 40; x < 48; ++x) img[static_cast<std::size_t>(y * W + x)] = fuhgl::math::Vec4{5.f, 5.f, 5.f, 0.f}; // non-skin (bright)
        for (int x = 48; x < W; ++x) depth[static_cast<std::size_t>(y * W + x)] = 1.5f; // depth step
    }
    const ch::SsssKernel k = ch::computeSsssKernel(25, strength, falloff);
    std::vector<fuhgl::math::Vec4> out;
    ch::ssssPassCpu(img, depth, nrm, W, H, true, 150.f, k, out); // footprint ~ +-10 px
    const fuhgl::math::Vec4 c = out[static_cast<std::size_t>(4 * W + 23)];
    CHECK(c.x > c.y && c.y >= c.z && c.x > 0.1f); // light bleeds red-first to the neighbors
    CHECK(out[static_cast<std::size_t>(4 * W + 20)].x < 1.f);   // and leaves the lit line
    // pixels next to the bright non-skin block do not pick it up
    CHECK_NEAR(out[static_cast<std::size_t>(4 * W + 38)].x, 0.1f, 0.02);
    CHECK_NEAR(out[static_cast<std::size_t>(4 * W + 44)].x, 5.f, 1e-6); // non-skin untouched
    // a skin pixel behind the depth step ignores the nearer surface
    CHECK_NEAR(out[static_cast<std::size_t>(4 * W + 50)].x, 0.1f, 0.02);
}

void testLodController(const ch::CharacterAsset& a) {
    // a 5-LOD stand-in with the default distance bands
    ch::CharacterAsset five;
    const float bands[5] = {4.f, 10.f, 25.f, 60.f, 1e9f};
    const std::uint32_t vcount[5] = {40000, 20000, 9000, 4000, 1500};
    for (int i = 0; i < 5; ++i) {
        ch::CharacterLod l;
        l.maxDistance = bands[i];
        l.mesh.vertexCount = vcount[i];
        l.features = (i < 2 ? (ch::LodSsss | ch::LodDetailNormals | ch::LodWrinkles | ch::LodEyePom) : 0u) |
                     (i < 3 ? (ch::LodDualLobe | ch::LodPsd | ch::LodExpressions) : 0u) | (i < 4 ? ch::LodDqs : 0u);
        five.lods.push_back(l);
    }
    ch::LodPolicy pol;
    std::vector<ch::LodState> st;
    const auto run = [&](float d) { return ch::updateCharacterLods({{&five, d, 1.f}}, st, pol).decisions[0]; };
    CHECK(run(3.f).lod == 0);
    CHECK(run(4.1f).lod == 0);   // hysteresis: just past the band edge stays
    CHECK(run(4.5f).lod == 1);   // clearly past it switches
    CHECK(run(3.9f).lod == 1);   // and does not pop back right away
    CHECK(run(3.5f).lod == 0);
    st.clear();
    const ch::LodDecision far = run(12.f);
    CHECK(far.lod == 2 && (far.features & ch::LodSsss) == 0); // SSSS + detail off beyond 10 m
    st.clear();
    // screen-size gating inside the near band: tiny on screen -> no SSSS / detail
    pol.verticalFovRadians = 0.9f;
    const ch::LodFrame small = ch::updateCharacterLods({{&five, 3.f, 0.05f}}, st, pol);
    CHECK(small.decisions[0].lod == 0);
    CHECK((small.decisions[0].features & (ch::LodSsss | ch::LodDetailNormals)) == 0);
    CHECK(!small.ssssPassNeeded);
    // vertex budget: the farthest characters are coarsened first
    st.clear();
    pol.vertexBudget = 70000;
    const ch::LodFrame b = ch::updateCharacterLods({{&five, 2.f, 1.f}, {&five, 3.5f, 1.f}, {&five, 9.f, 1.f}}, st, pol);
    CHECK(b.totalVertices <= 70000);
    CHECK(b.decisions[0].lod == 0);        // nearest keeps full detail
    CHECK(b.decisions[2].lod > 1);         // farthest paid for it
    CHECK(b.ssssPassNeeded);
    // the real asset: two LODs, every decision valid
    st.clear();
    pol.vertexBudget = 0;
    const ch::LodFrame r = ch::updateCharacterLods({{&a, 1.f, 1.f}, {&a, 30.f, 1.f}}, st, pol);
    CHECK(r.decisions[0].lod == 0 && r.decisions[1].lod == 1);
    CHECK(r.decisions[1].vertices == a.lods[1].mesh.vertexCount);
}

void testHeadRefinement() {
    // adaptive narrow-band sampling == dense sampling (same signs -> same marching cubes mesh)
    pg::HumanTraits t;
    t.sex = pg::Sex::Male;
    pg::HumanBlueprint bp = pg::deriveHumanBlueprint(t, 2u);
    bp.strandHair = true;
    const pg::Skeleton s = pg::buildHumanSkeleton(bp);
    const pg::Anatomy an = pg::deriveHumanAnatomy(bp);
    const pg::AnatomyField f(s, an);
    const auto fn = [&](const Vec3& p) { return f(p); };
    Vec3 mn, mx;
    s.bounds(mn, mx);
    const pg::VolumeGrid dense = pg::sampleField(fn, mn, mx, 24, 64, 20);
    const pg::VolumeGrid adapt = pg::sampleFieldAdaptive(fn, mn, mx, 24, 64, 20);
    std::size_t signDiff = 0;
    for (std::size_t i = 0; i < dense.values.size(); ++i) signDiff += (dense.values[i] < 0.f) != (adapt.values[i] < 0.f);
    CHECK(signDiff == 0);
    // head children are never linked (no full-radius link capsules -> no egg/ball skull);
    // former link children stay body volumes, not overlays
    int head = -1;
    for (std::size_t i = 0; i < s.nodes.size(); ++i)
        if (s.nodes[i].name == "head") head = static_cast<int>(i);
    bool linked = false, faceMassStructural = false;
    for (const pg::SkeletonNode& nd : s.nodes) {
        if (nd.parent == head && nd.linkToParent && !nd.carve) linked = true; // carves never link
        if (nd.name == "faceMass") faceMassStructural = nd.structural;
    }
    CHECK(!linked);
    CHECK(faceMassStructural);
    // head region refinement: stitched mesh is closed and 2-manifold, much denser on the head
    pg::SurfaceMasks surf = pg::extractSurface(s, an, 128); // resolves the neck muscles at the cut
    const std::size_t before = surf.mesh.vertexCount();
    CHECK(ch::refineHeadRegion(surf, s, an, 150));
    CHECK(surf.mesh.vertexCount() > before);
    CHECK(surf.curvature.size() == surf.mesh.vertexCount() && surf.material.size() == surf.mesh.vertexCount());
    std::map<std::pair<unsigned, unsigned>, int> edges;
    for (std::size_t k = 0; k + 2 < surf.mesh.indices.size(); k += 3)
        for (int e = 0; e < 3; ++e) ++edges[{surf.mesh.indices[k + static_cast<std::size_t>(e)], surf.mesh.indices[k + static_cast<std::size_t>((e + 1) % 3)]}];
    std::size_t boundary = 0, dup = 0;
    for (const auto& kv : edges) {
        if (kv.second > 1) ++dup;
        if (!edges.count({kv.first.second, kv.first.first})) ++boundary;
    }
    CHECK(boundary == 0);
    CHECK(dup == 0);
    // the eye opening is free: the surface right in front of the eyeball is the eyeball
    int eye = -1;
    for (std::size_t i = 0; i < s.nodes.size(); ++i)
        if (s.nodes[i].name == "eyeR") eye = static_cast<int>(i);
    const Vec3 ec = s.worldPos(eye);
    const float er = s.nodes[static_cast<std::size_t>(eye)].radius;
    CHECK(std::fabs(f(ec + Vec3{0.f, 0.f, er})) < 0.1f * er);
}

void testZombieHuman() {
    pg::HumanTraits t;
    t.sex = pg::Sex::Male;
    t.ageYears = 40.f;
    pg::ZombieParams zp;
    zp.decay = 0.6f;
    zp.seed = 5u;
    const ch::CharacterAsset z = ch::bakeHumanCharacter(t, 9u, smallOptions(), &zp);
    CHECK(z.zombie);
    CHECK(z.findMorph("Decay") >= 0);
    CHECK(z.findClip("attack") >= 0 && z.findClip("walk") >= 0 && z.findClip("idle") >= 0);
    CHECK(z.findClip("run") < 0);
    CHECK(z.materials.eye.milkiness > 0.5f);
    // bind pose: rigging A-pose (arms 40 deg, clean skinning); the clips raise them forward
    const int sh = z.skeleton.find("shoulderL"), wr = z.skeleton.find("wristL");
    CHECK(z.skeleton.bindPos[static_cast<std::size_t>(wr)].y < z.skeleton.bindPos[static_cast<std::size_t>(sh)].y - 0.3f);
    ch::JointPose pose;
    const ch::CharacterClip& walk = z.clips[static_cast<std::size_t>(z.findClip("walk"))];
    ch::sampleRetargetedClip(z.skeleton, z.skeleton, walk, 0.2f, pose);
    CHECK(pose.pos[static_cast<std::size_t>(wr)].y > z.skeleton.bindPos[static_cast<std::size_t>(wr)].y + 0.05f);
    // non-zombie humans: the clips lower the arms from the A-pose bind
    {
        const ch::CharacterAsset h = ch::bakeHumanCharacter(t, 9u, smallOptions());
        const int hw = h.skeleton.find("wristL");
        ch::JointPose hp;
        ch::sampleRetargetedClip(h.skeleton, h.skeleton, h.clips[static_cast<std::size_t>(h.findClip("idle"))], 0.f, hp);
        CHECK(hp.pos[static_cast<std::size_t>(hw)].y < h.skeleton.bindPos[static_cast<std::size_t>(hw)].y - 0.05f);
    }
    // the raised zombie arms drive the shoulder flexion corrective
    std::vector<fuhgl::math::Mat4> mats;
    std::vector<ch::DualQuat> dqs;
    ch::skinningPalette(z.skeleton, pose, mats, &dqs);
    std::vector<float> dw;
    ch::evaluatePoseDrivers(z.poseDrivers, z.skeleton, dqs, dw);
    float flex = 0.f;
    for (std::size_t i = 0; i < z.poseDrivers.size(); ++i)
        if (z.poseDrivers[i].name.find("_flex") != std::string::npos && z.poseDrivers[i].name.rfind("shoulder", 0) == 0)
            flex = std::fmax(flex, dw[i]);
    CHECK(flex > 0.4f);
    // zombie decay morph exists on the zombie topology and moves vertices
    const ch::MorphRange& dr = z.lods[0].morphs.ranges[static_cast<std::size_t>(z.findMorph("Decay"))];
    CHECK(dr.count > 0 && dr.maxDisplacement > 0.f);
    bool wound = false;
    for (ch::BodyRegion r : z.lods[0].mesh.region) wound = wound || r == ch::BodyRegion::Wound;
    CHECK(wound);
}

void testCreatures() {
    pg::Ecology eco;
    eco.bodyMassKg = 30.f;
    const ch::CharacterAsset c = ch::bakeCreatureCharacter(eco, 3u, smallOptions());
    CHECK(c.kind == ch::CharacterKind::Creature);
    CHECK(c.findMorph("Mass") >= 0 && c.findMorph("LegLength") >= 0);
    CHECK(c.findClip("idle") >= 0 && c.findClip("walk") >= 0 && c.findClip("run") >= 0);
    CHECK(c.skeleton.jointCount() > 10);
    CHECK(c.poseDrivers.size() >= 4); // every knee / elbow of the four legs
    float anyMask = 0.f;
    for (std::uint32_t v = 0; v < c.lods[0].mesh.vertexCount; ++v)
        anyMask = std::fmax(anyMask, static_cast<float>(c.lods[0].mesh.wrinkleMask0[v] | c.lods[0].mesh.wrinkleMask1[v]));
    CHECK(anyMask == 0.f); // no human face zones on animals
    CHECK(ch::bakeCharacterTextures(c).size() == 3); // detail + iris albedo/height
    CHECK(c.lods[0].mesh.vertexCount > 0);
    pg::ZombieParams zp;
    zp.decay = 0.7f;
    const ch::CharacterAsset zc = ch::bakeCreatureCharacter(eco, 3u, smallOptions(), &zp);
    CHECK(zc.findClip("attack") >= 0 && zc.findMorph("Decay") >= 0);
    // the attack clip moves the head
    const ch::CharacterClip& at = zc.clips[static_cast<std::size_t>(zc.findClip("attack"))];
    ch::JointPose p0, p1;
    ch::sampleRetargetedClip(zc.skeleton, zc.skeleton, at, 0.f, p0);
    ch::sampleRetargetedClip(zc.skeleton, zc.skeleton, at, 0.4f * at.clip.duration, p1);
    const std::size_t hd = static_cast<std::size_t>(zc.skeleton.find("head"));
    CHECK(fuhgl::math::length(p1.pos[hd] - p0.pos[hd]) > 0.01f);
}

void testHalfAndBudget() {
    for (float f : {0.f, 1.f, -2.5f, 0.0001234f, 1e-6f, 65504.f, 0.33333f}) {
        const float r = ch::halfToFloat(ch::floatToHalf(f));
        CHECK(std::fabs(r - f) <= std::fabs(f) * 1e-3f + 6e-8f);
    }
    CHECK(ch::floatToHalf(1.f) == 0x3C00u);
    CHECK(std::isinf(ch::halfToFloat(ch::floatToHalf(1e6f))));
    ch::TextureDesc t;
    t.format = ch::TextureFormat::BC7;
    t.width = t.height = 4096;
    t.mipCount = 13;
    const std::uint64_t b = ch::textureBytes(t);
    CHECK(b > 16u * 1024u * 1024u && b < 22u * 1024u * 1024u); // 16 MiB + ~1/3 mips
    t.format = ch::TextureFormat::BC4;
    CHECK(ch::textureBytes(t) * 2u == b);
}

} // namespace

void runCharacterTests() {
    pg::HumanTraits t;
    t.sex = pg::Sex::Female;
    t.ageYears = 30.f;
    const unsigned seed = 4u;
    const ch::CharacterAsset a = ch::bakeHumanCharacter(t, seed, smallOptions());
    testHumanAsset(a);
    testEyeballs(a);
    testMorphing(a);
    testRetargeting(a, t, seed);
    testSkinning(a, t, seed);
    {
        // shading data needs a face-resolving mesh (forehead / ears / eyes)
        ch::CharacterBakeOptions o = smallOptions();
        o.lodResolutions = {160};
        o.lodDistances = {1e9f};
        o.bodyTargets = false;
        o.correctives = false;
        testShadingData(ch::bakeHumanCharacter(t, seed, o));
    }
    testBrdfMirrors();
    testTextures(a);
    testSsss();
    testHeadRefinement();
    testLodController(a);
    testZombieHuman();
    testCreatures();
    testHalfAndBudget();
}
