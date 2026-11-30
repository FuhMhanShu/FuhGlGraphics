// Unit tests for the character pipeline steps 1 + 2 (docs/CHARACTER_PIPELINE.md): asset layout,
// shared-topology morph targets (body, face, expressions, zombie decay), SIMD vs. scalar vs.
// GPU-emulated morphing, joint regressor + retargeting, retargeted clips, zombie posture
// clips, creature assets, half floats and texture budgets; step 2: DQS vs. LBS (candy wrapper),
// vertex shader model == CPU DQS, pose drivers, corrective bake quality.

#include "test_framework.hpp"

#include <fuhglgraphics/character/character_bake.hpp>
#include <fuhglgraphics/character/character_skinning.hpp>

#include <algorithm>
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
    CHECK(a.materials.find(ch::MaterialSlot::WrinkleMask0) != nullptr);
    CHECK(a.materials.find(ch::MaterialSlot::Normal)->format == ch::TextureFormat::BC5);
    CHECK(a.materials.find(ch::MaterialSlot::Albedo)->format == ch::TextureFormat::BC7_sRGB);

    const ch::MeshStreams& m = a.lods[0].mesh;
    bool weightsOk = true, tangentsOk = true;
    for (std::uint32_t v = 0; v < m.vertexCount; ++v) {
        std::uint32_t s = 0;
        for (int k = 0; k < 4; ++k) s += m.skin[v].weight[static_cast<std::size_t>(k)];
        if (s != 65535u) weightsOk = false;
        const Vec3 t{m.tangent[v].x, m.tangent[v].y, m.tangent[v].z};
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
    CHECK(eSimd < 1e-5f);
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
    const pg::HumanBlueprint bp = pg::deriveHumanBlueprint(traits, seed);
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
    // bind pose: arms hang (clean skinning); the clips raise them
    const int sh = z.skeleton.find("shoulderL"), wr = z.skeleton.find("wristL");
    CHECK(z.skeleton.bindPos[static_cast<std::size_t>(wr)].y < z.skeleton.bindPos[static_cast<std::size_t>(sh)].y - 0.3f);
    ch::JointPose pose;
    const ch::CharacterClip& walk = z.clips[static_cast<std::size_t>(z.findClip("walk"))];
    ch::sampleRetargetedClip(z.skeleton, z.skeleton, walk, 0.2f, pose);
    CHECK(pose.pos[static_cast<std::size_t>(wr)].y > z.skeleton.bindPos[static_cast<std::size_t>(wr)].y + 0.2f);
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
    testMorphing(a);
    testRetargeting(a, t, seed);
    testSkinning(a, t, seed);
    testZombieHuman();
    testCreatures();
    testHalfAndBudget();
}
