// Character pipeline screenshot (steps 1-4): bakes humans, a zombie and a creature, then runs
// the real GPU path headless (surfaceless EGL): morph compute pass -> PSD driver compute
// pass -> DQS/PSD skinning vertex shader -> skin + eye pixel shaders (diffuse / specular /
// normal targets) -> separable SSSS (the LOD controller decides LODs + features) ->
// composite (ACES tonemap). Writes <prefix>_portrait.png, <prefix>_portrait_nosss.png,
// <prefix>_portrait_male.png and <prefix>_lineup.png. Exit code 2 without GL 4.3.

#include <fuhglgraphics/character/character_bake.hpp>
#include <fuhglgraphics/character/character_shading.hpp>
#include <fuhglgraphics/character/character_skinning.hpp>
#include <fuhglgraphics/character/character_ssss.hpp>
#include <fuhglgraphics/procedural/humangen.hpp>
#include <fuhglgraphics/character/character_textures.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/gl/loader.hpp>

#include "../screenshot/png_writer.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

namespace ch = fuhglgraphics::character;
namespace pg = fuhglgraphics::procedural;
namespace m = fuhgl::math;
using namespace fuhgl::gl;

constexpr GLenum kRgtc1 = 0x8DBB;     // GL_COMPRESSED_RED_RGTC1 (BC4)
constexpr GLenum kRgtc2 = 0x8DBD;     // GL_COMPRESSED_RG_RGTC2 (BC5)
constexpr GLenum kBptc = 0x8E8C;      // GL_COMPRESSED_RGBA_BPTC_UNORM (BC7)
constexpr GLenum kBptcSrgb = 0x8E8D;  // GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM (BC7 sRGB)

const Functions& G() { return functions(); }

GLuint compile(GLenum type, const std::string& src, const char* name) {
    const GLuint s = G().glCreateShader(type);
    const char* p = src.c_str();
    G().glShaderSource(s, 1, &p, nullptr);
    G().glCompileShader(s);
    GLint ok = 0;
    G().glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[4096];
        G().glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        std::fprintf(stderr, "%s: compile error\n%s\n", name, log);
        std::exit(1);
    }
    return s;
}

GLuint program(std::initializer_list<std::pair<GLenum, std::string>> stages, const char* name) {
    const GLuint p = G().glCreateProgram();
    for (const auto& st : stages) G().glAttachShader(p, compile(st.first, st.second, name));
    G().glLinkProgram(p);
    GLint ok = 0;
    G().glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[4096];
        G().glGetProgramInfoLog(p, sizeof(log), nullptr, log);
        std::fprintf(stderr, "%s: link error\n%s\n", name, log);
        std::exit(1);
    }
    return p;
}

template <class T>
GLuint buffer(GLenum target, const std::vector<T>& data, GLenum usage = GL_STATIC_DRAW) {
    GLuint b = 0;
    G().glGenBuffers(1, &b);
    G().glBindBuffer(target, b);
    const GLsizeiptr bytes = static_cast<GLsizeiptr>(data.size() * sizeof(T));
    G().glBufferData(target, bytes > 0 ? bytes : 16, data.empty() ? nullptr : data.data(), usage);
    return b;
}

GLuint rawBuffer(GLenum target, const void* data, std::size_t bytes) {
    GLuint b = 0;
    G().glGenBuffers(1, &b);
    G().glBindBuffer(target, b);
    G().glBufferData(target, static_cast<GLsizeiptr>(bytes > 0 ? bytes : 16), data, GL_DYNAMIC_DRAW);
    return b;
}

GLuint uploadTexture(const ch::TexturePayload& p) {
    GLenum fmt = kRgtc2;
    switch (p.desc.format) {
        case ch::TextureFormat::BC4: fmt = kRgtc1; break;
        case ch::TextureFormat::BC5: fmt = kRgtc2; break;
        case ch::TextureFormat::BC7: fmt = kBptc; break;
        case ch::TextureFormat::BC7_sRGB: fmt = kBptcSrgb; break;
        default: break;
    }
    GLuint t = 0;
    G().glGenTextures(1, &t);
    G().glBindTexture(GL_TEXTURE_2D, t);
    GLsizei w = static_cast<GLsizei>(p.desc.width), h = static_cast<GLsizei>(p.desc.height);
    for (std::size_t i = 0; i < p.mips.size(); ++i) {
        G().glCompressedTexImage2D(GL_TEXTURE_2D, static_cast<GLint>(i), fmt, w, h, 0,
                                   static_cast<GLsizei>(p.mips[i].size()), p.mips[i].data());
        w = std::max(1, w / 2);
        h = std::max(1, h / 2);
    }
    const bool tile = p.desc.slot == ch::MaterialSlot::DetailNormal || p.desc.slot == ch::MaterialSlot::WrinkleNormal;
    G().glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, static_cast<GLint>(p.mips.size()) - 1);
    G().glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    G().glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    G().glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, tile ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    G().glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, tile ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    return t;
}

/// @brief One drawable character instance (asset + LOD + morph weights + pose).
struct Instance {
    const ch::CharacterAsset* asset = nullptr;
    std::string clip;
    float time = 0.f;
    std::vector<std::pair<std::string, float>> morphs;
    m::Mat4 model;
    float armDeg = -1.f; ///< >= 0: upper arms posed to this angle from vertical (A-pose sheets)
};

/// @brief Rotates both arms (all joints below the shoulders) in the frontal plane so the
/// upper arm stands `deg` from vertical (model-space pose).
void poseArms(const ch::SkeletonData& sk, ch::JointPose& pose, float deg) {
    for (const char* s : {"L", "R"}) {
        const int sh = sk.find(std::string("shoulder") + s), el = sk.find(std::string("elbow") + s);
        if (sh < 0 || el < 0) continue;
        const m::Vec3 c = pose.pos[static_cast<std::size_t>(sh)], d = pose.pos[static_cast<std::size_t>(el)] - c;
        const float sx = c.x > 0.f ? 1.f : -1.f;
        const float a = sx * (deg * 3.14159265f / 180.f - std::atan2(sx * d.x, -d.y));
        const m::Quat q = m::fromAxisAngle(a, {0.f, 0.f, 1.f});
        for (std::size_t j = 0; j < sk.jointCount(); ++j) {
            bool under = static_cast<int>(j) == sh;
            for (int p = sk.parent[j]; p >= 0 && !under; p = sk.parent[static_cast<std::size_t>(p)]) under = p == sh;
            if (!under) continue;
            pose.pos[j] = c + q * (pose.pos[j] - c);
            pose.rot[j] = q * pose.rot[j];
        }
    }
}

/// @brief GPU state of one character asset (shared textures, per-LOD programs).
struct AssetGpu {
    GLuint texDetail = 0, texWrinkle = 0, texIris = 0, texIrisH = 0;
};

AssetGpu uploadAsset(const ch::CharacterAsset& a) {
    AssetGpu g;
    for (const ch::TexturePayload& p : ch::bakeCharacterTextures(a)) {
        const GLuint t = uploadTexture(p);
        switch (p.desc.slot) {
            case ch::MaterialSlot::DetailNormal: g.texDetail = t; break;
            case ch::MaterialSlot::WrinkleNormal: g.texWrinkle = t; break;
            case ch::MaterialSlot::IrisAlbedo: g.texIris = t; break;
            case ch::MaterialSlot::IrisHeight: g.texIrisH = t; break;
            default: break;
        }
    }
    if (!g.texWrinkle) g.texWrinkle = g.texDetail; // masks are zero anyway
    return g;
}

void bindTex(GLuint unit, GLuint tex) {
    G().glActiveTexture(GL_TEXTURE0 + unit);
    G().glBindTexture(GL_TEXTURE_2D, tex);
}

/// @brief Runs morph + driver compute passes and draws skin + eye submeshes.
void drawInstance(const Instance& in, const AssetGpu& gpu, const m::Mat4& viewProj, const m::Vec3& camPos,
                  const std::vector<ch::CharacterLight>& lights, GLuint progMorph, GLuint progDrivers,
                  const ch::LodDecision& dec, bool ssss) {
    const ch::CharacterAsset& a = *in.asset;
    const int lodIdx = dec.lod;
    const ch::CharacterLod& lod = a.lods[static_cast<std::size_t>(lodIdx)];
    std::uint32_t features = dec.features;
    if (!ssss) features &= ~static_cast<std::uint32_t>(ch::LodSsss);
    std::printf("  %-28s LOD%d (%u vertices) screen %.2f features 0x%02x\n", a.name.c_str(), lodIdx,
                lod.mesh.vertexCount, dec.screenFraction, features);

    // weights + retargeted skeleton + pose
    std::vector<float> w(a.morphTargets.size(), 0.f);
    for (const auto& mw : in.morphs)
        if (a.findMorph(mw.first) >= 0) w[static_cast<std::size_t>(a.findMorph(mw.first))] = mw.second;
    const auto active = ch::gatherActiveMorphs(a.morphTargets, w);
    ch::SkeletonData sk;
    ch::retargetSkeleton(a, active, sk);
    ch::JointPose pose;
    const int ci = a.findClip(in.clip);
    if (ci >= 0) ch::sampleRetargetedClip(a.skeleton, sk, a.clips[static_cast<std::size_t>(ci)], in.time, pose);
    else { pose.pos = sk.bindPos; pose.rot.assign(sk.jointCount(), m::Quat{}); }
    if (in.armDeg >= 0.f) poseArms(sk, pose, in.armDeg);
    std::vector<m::Mat4> mats;
    std::vector<ch::DualQuat> dqs;
    ch::skinningPalette(sk, pose, mats, &dqs);
    std::vector<float> dqData;
    for (const ch::DualQuat& d : dqs)
        dqData.insert(dqData.end(), {d.real.x, d.real.y, d.real.z, d.real.w, d.dual.x, d.dual.y, d.dual.z, d.dual.w});

    // buffers
    const ch::GpuMorphBuffers mb = ch::packBodyMorphsForGpu(a, static_cast<std::size_t>(lodIdx));
    const ch::GpuCorrectiveBuffers cb = ch::packCorrectivesForGpu(a, static_cast<std::size_t>(lodIdx));
    const std::vector<std::uint32_t> drivers = ch::packPoseDriversForGpu(a.poseDrivers, sk);
    const GLuint bBase = buffer(GL_SHADER_STORAGE_BUFFER, mb.baseVertex);
    const GLuint bRange = buffer(GL_SHADER_STORAGE_BUFFER, mb.vertexRange);
    const GLuint bEntries = buffer(GL_SHADER_STORAGE_BUFFER, mb.entries);
    const GLuint bWeights = buffer(GL_SHADER_STORAGE_BUFFER, w);
    const GLuint bOut = rawBuffer(GL_SHADER_STORAGE_BUFFER, nullptr, mb.baseVertex.size() * sizeof(float));
    const GLuint bDq = buffer(GL_SHADER_STORAGE_BUFFER, dqData);
    const GLuint bCRange = buffer(GL_SHADER_STORAGE_BUFFER, cb.vertexRange);
    const GLuint bCEntries = buffer(GL_SHADER_STORAGE_BUFFER, cb.entries);
    const GLuint bCWeights = rawBuffer(GL_SHADER_STORAGE_BUFFER, nullptr, std::max<std::size_t>(1, a.poseDrivers.size()) * 4);
    const GLuint bDrivers = buffer(GL_SHADER_STORAGE_BUFFER, drivers);

    // 1. morph pass (body / face / expression targets)
    G().glUseProgram(progMorph);
    G().glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, bBase);
    G().glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, bRange);
    G().glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, bEntries);
    G().glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, bWeights);
    G().glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 4, bOut);
    G().glUniform1ui(0, mb.vertexCount);
    G().glDispatchCompute((mb.vertexCount + 63u) / 64u, 1, 1);
    // 2. PSD drivers from the pose
    G().glUseProgram(progDrivers);
    G().glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 5, bDq);
    G().glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 9, bDrivers);
    G().glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 8, bCWeights);
    G().glUniform1ui(0, static_cast<GLuint>(a.poseDrivers.size()));
    if (!a.poseDrivers.empty()) G().glDispatchCompute((static_cast<GLuint>(a.poseDrivers.size()) + 63u) / 64u, 1, 1);
    G().glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);

    // 3. vertex streams
    const std::vector<ch::SkinVertex> sv = ch::packSkinVertices(lod.mesh);
    const std::vector<ch::SurfaceVertex> su = ch::packSurfaceVertices(lod.mesh);
    const ch::MaterialSubmeshes sm = ch::splitByMaterial(lod.mesh);
    GLuint vao = 0;
    G().glGenVertexArrays(1, &vao);
    G().glBindVertexArray(vao);
    const GLuint vbSkin = buffer(GL_ARRAY_BUFFER, sv);
    G().glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 32, reinterpret_cast<const void*>(0));
    G().glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, 32, reinterpret_cast<const void*>(8));
    G().glVertexAttribIPointer(2, 4, GL_UNSIGNED_SHORT, 32, reinterpret_cast<const void*>(12));
    G().glVertexAttribPointer(3, 4, GL_UNSIGNED_SHORT, GL_TRUE, 32, reinterpret_cast<const void*>(20));
    G().glVertexAttribIPointer(4, 4, GL_UNSIGNED_BYTE, 32, reinterpret_cast<const void*>(28));
    const GLuint vbSurf = buffer(GL_ARRAY_BUFFER, su);
    for (GLuint l = 5; l <= 7; ++l)
        G().glVertexAttribPointer(l, 4, GL_UNSIGNED_BYTE, GL_TRUE, 12, reinterpret_cast<const void*>(static_cast<std::size_t>(l - 5) * 4));
    for (GLuint l = 0; l <= 7; ++l) G().glEnableVertexAttribArray(l);
    const GLuint ib = buffer(GL_ELEMENT_ARRAY_BUFFER, sm.indices);

    // 4. uniforms
    const ch::LightsUbo lu = ch::makeLightsUbo(camPos, {0.16f, 0.18f, 0.21f}, {0.06f, 0.05f, 0.04f}, lights);
    const ch::SkinUbo skU = ch::makeSkinUbo(a, ch::wrinkleWeights(a, w));
    const ch::EyeUbo eyU = ch::makeEyeUbo(a);
    const GLuint u0 = rawBuffer(GL_UNIFORM_BUFFER, &lu, sizeof(lu));
    const GLuint u1 = rawBuffer(GL_UNIFORM_BUFFER, &skU, sizeof(skU));
    const GLuint u2 = rawBuffer(GL_UNIFORM_BUFFER, &eyU, sizeof(eyU));
    G().glBindBufferBase(GL_UNIFORM_BUFFER, 0, u0);
    G().glBindBufferBase(GL_UNIFORM_BUFFER, 1, u1);
    G().glBindBufferBase(GL_UNIFORM_BUFFER, 2, u2);
    G().glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 4, bOut);
    G().glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 5, bDq);
    G().glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 6, bCRange);
    G().glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 7, bCEntries);
    G().glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 8, bCWeights);
    bindTex(0, gpu.texDetail);
    bindTex(1, gpu.texWrinkle);
    bindTex(2, gpu.texIris);
    bindTex(3, gpu.texIrisH);

    const std::string vs = ch::skinVertexShaderGlsl();
    const GLuint progSkin = program({{GL_VERTEX_SHADER, vs}, {GL_FRAGMENT_SHADER, ch::skinFragmentShaderGlsl(features)}}, "skin");
    const GLuint progEye = program({{GL_VERTEX_SHADER, vs}, {GL_FRAGMENT_SHADER, ch::eyeFragmentShaderGlsl(features)}}, "eye");
    std::uint32_t flags = 0;
    if (features & ch::LodDqs) flags |= ch::SkinDqs;
    if (features & ch::LodPsd) flags |= ch::SkinPsd;
    for (const GLuint p : {progSkin, progEye}) {
        G().glUseProgram(p);
        G().glUniformMatrix4fv(0, 1, GL_FALSE, in.model.m);
        G().glUniformMatrix4fv(1, 1, GL_FALSE, viewProj.m);
        G().glUniform1ui(2, flags);
        const std::uint32_t first = p == progSkin ? sm.skinFirst : sm.eyeFirst;
        const std::uint32_t count = p == progSkin ? sm.skinCount : sm.eyeCount;
        if (count > 0)
            G().glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(count), GL_UNSIGNED_INT,
                               reinterpret_cast<const void*>(static_cast<std::size_t>(first) * 4u));
    }
    G().glFinish();
    (void)vbSkin; (void)vbSurf; (void)ib;
}

/// @brief Renders instances into diffuse/specular targets, composites, writes a PNG.
GLuint colorTarget(int W, int H, GLenum fmt) {
    GLuint t = 0;
    G().glGenTextures(1, &t);
    G().glBindTexture(GL_TEXTURE_2D, t);
    G().glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(fmt), W, H, 0, GL_RGBA, GL_FLOAT, nullptr);
    G().glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    G().glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    G().glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    G().glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}

// reference-sheet mode: orthographic (half height gOrthoHalfH), white background, soft even
// lighting without rim light (0 = normal perspective studio render)
float gOrthoHalfH = 0.f;

bool render(const char* path, int W, int H, const std::vector<Instance>& insts, const std::vector<AssetGpu>& gpus,
            const m::Vec3& eye, const m::Vec3& target, float fovDeg, bool ssss) {
    // targets: diffuse (a = scatter width), specular, normal, depth
    GLuint fbo = 0, tex[4] = {0, 0, 0, 0};
    G().glGenFramebuffers(1, &fbo);
    G().glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    tex[0] = colorTarget(W, H, GL_RGBA16F);
    tex[1] = colorTarget(W, H, GL_RGBA16F);
    tex[3] = colorTarget(W, H, GL_RGBA16F);
    G().glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[0], 0);
    G().glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, tex[1], 0);
    G().glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, tex[3], 0);
    G().glGenTextures(1, &tex[2]);
    G().glBindTexture(GL_TEXTURE_2D, tex[2]);
    G().glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, W, H, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    G().glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    G().glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    G().glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, tex[2], 0);
    const GLenum bufs[3] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1, GL_COLOR_ATTACHMENT2};
    G().glDrawBuffers(3, bufs);
    if (G().glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return false;
    G().glViewport(0, 0, W, H);
    G().glClearColor(0.f, 0.f, 0.f, 0.f);
    G().glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    G().glEnable(GL_DEPTH_TEST);
    G().glEnable(GL_CULL_FACE);

    const float fovY = fovDeg * 3.14159265f / 180.f, zNear = 0.05f, zFar = 50.f;
    const float asp = static_cast<float>(W) / H, oh = gOrthoHalfH;
    const m::Mat4 vp = (oh > 0.f ? m::ortho(-oh * asp, oh * asp, -oh, oh, zNear, zFar) : m::perspective(fovY, asp, zNear, zFar)) *
                       m::lookAt(eye, target, {0.f, 1.f, 0.f});
    const m::Vec3 vd = m::normalize(target - eye);
    std::vector<ch::CharacterLight> lights = oh > 0.f ? std::vector<ch::CharacterLight>{
        {true, m::normalize(vd + m::Vec3{0.f, -0.35f, 0.f}), {3.2f, 3.2f, 3.2f}, 0.f},                  // soft key along the view
        {true, m::normalize(vd + m::Vec3{0.8f * vd.z, -0.2f, -0.8f * vd.x}), {1.3f, 1.3f, 1.3f}, 0.f},   // even side fills
        {true, m::normalize(vd + m::Vec3{-0.8f * vd.z, -0.2f, 0.8f * vd.x}), {1.3f, 1.3f, 1.3f}, 0.f},
    } : std::vector<ch::CharacterLight>{
        {true, m::normalize(m::Vec3{0.45f, -0.55f, -0.70f}), {5.2f, 4.8f, 4.3f}, 0.f},   // warm key, front left
        {true, m::normalize(m::Vec3{-0.5f, -0.25f, 0.85f}), {1.3f, 1.6f, 2.2f}, 0.f},    // cool rim from behind
        {false, eye + m::Vec3{2.5f, 0.5f, -0.5f}, {3.f, 3.f, 3.3f}, 12.f},               // fill
    };
    const GLuint progMorph = program({{GL_COMPUTE_SHADER, ch::morphComputeShaderGlsl()}}, "morph");
    const GLuint progDrivers = program({{GL_COMPUTE_SHADER, ch::poseDriverComputeShaderGlsl()}}, "drivers");
    // LOD controller: distance bands + hysteresis, screen size, vertex budget, features
    std::vector<ch::LodRequest> reqs;
    for (const Instance& in : insts) {
        const m::Vec3 pos{in.model.m[12], in.model.m[13], in.model.m[14]};
        const ch::MeshStreams& l0 = in.asset->lods[0].mesh;
        const float radius = 0.5f * m::length(l0.boundsMax - l0.boundsMin);
        reqs.push_back({in.asset, m::length(eye - (pos + (l0.boundsMin + l0.boundsMax) * 0.5f)), radius});
    }
    std::vector<ch::LodState> lodState;
    ch::LodPolicy policy;
    policy.verticalFovRadians = fovY;
    policy.vertexBudget = 400000;
    const ch::LodFrame lf = ch::updateCharacterLods(reqs, lodState, policy);
    std::printf("  LOD frame: %llu vertices, SSSS pass %s\n", static_cast<unsigned long long>(lf.totalVertices),
                lf.ssssPassNeeded && ssss ? "on" : "off");
    for (std::size_t i = 0; i < insts.size(); ++i)
        drawInstance(insts[i], gpus[i], vp, eye, lights, progMorph, progDrivers, lf.decisions[i], ssss);

    // separable SSSS: horizontal diffuse -> tmp, vertical tmp -> diffuse (skipped if unused)
    G().glDisable(GL_DEPTH_TEST);
    G().glDisable(GL_CULL_FACE);
    GLuint emptyVao = 0;
    G().glGenVertexArrays(1, &emptyVao);
    G().glBindVertexArray(emptyVao);
    if (ssss && lf.ssssPassNeeded) {
        const int N = 25;
        const ch::SkinMaterial& sm = insts.front().asset->materials.skin;
        const ch::SsssKernel kernel = ch::computeSsssKernel(N, sm.scatterStrength, sm.scatterFalloff);
        const GLuint progSsss = program({{GL_VERTEX_SHADER, ch::fullscreenVertexShaderGlsl()},
                                         {GL_FRAGMENT_SHADER, ch::ssssFragmentShaderGlsl(N)}}, "ssss");
        const GLuint tmp = colorTarget(W, H, GL_RGBA16F);
        GLuint pfbo[2] = {0, 0};
        G().glGenFramebuffers(2, pfbo);
        G().glBindFramebuffer(GL_FRAMEBUFFER, pfbo[0]);
        G().glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tmp, 0);
        G().glBindFramebuffer(GL_FRAMEBUFFER, pfbo[1]);
        G().glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[0], 0);
        G().glUseProgram(progSsss);
        std::vector<float> kd;
        for (const m::Vec4& k : kernel.samples) kd.insert(kd.end(), {k.x, k.y, k.z, k.w});
        using Uniform4fv = void (*)(GLint, GLsizei, const GLfloat*);
        reinterpret_cast<Uniform4fv>(procAddress("glUniform4fv"))(4, N, kd.data());
        G().glUniform2f(1, zNear, zFar);
        G().glUniform1f(2, 1.f / std::tan(0.5f * fovY));
        G().glUniform1f(3, static_cast<float>(W) / H);
        bindTex(1, tex[2]);
        bindTex(2, tex[3]);
        for (int pass = 0; pass < 2; ++pass) {
            G().glBindFramebuffer(GL_FRAMEBUFFER, pfbo[pass]);
            const GLenum b0 = GL_COLOR_ATTACHMENT0;
            G().glDrawBuffers(1, &b0);
            G().glUniform2f(0, pass == 0 ? 1.f : 0.f, pass == 0 ? 0.f : 1.f);
            bindTex(0, pass == 0 ? tex[0] : tmp);
            G().glDrawArrays(GL_TRIANGLES, 0, 3);
        }
    }

    // composite: diffuse + specular, ACES, sRGB; vignette background
    GLuint out = 0, outFbo = 0;
    G().glGenTextures(1, &out);
    G().glBindTexture(GL_TEXTURE_2D, out);
    G().glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    G().glGenFramebuffers(1, &outFbo);
    G().glBindFramebuffer(GL_FRAMEBUFFER, outFbo);
    G().glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, out, 0);
    const GLuint comp = program({{GL_VERTEX_SHADER, R"GLSL(#version 430 core
out vec2 vUv;
void main() {
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    vUv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
})GLSL"}, {GL_FRAGMENT_SHADER, R"GLSL(#version 430 core
in vec2 vUv;
out vec4 o;
layout(binding = 0) uniform sampler2D uDiffuse;
layout(binding = 1) uniform sampler2D uSpecular;
layout(binding = 2) uniform sampler2D uDepth;
layout(location = 0) uniform float uWhite;
vec3 aces(vec3 x) { return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0); }
void main() {
    float d = texture(uDepth, vUv).r;
    vec2 c = vUv - 0.5;
    vec3 bg = uWhite > 0.5 ? vec3(1.0) : mix(vec3(0.035, 0.038, 0.045), vec3(0.13, 0.14, 0.16), vUv.y) * (1.0 - 0.6 * dot(c, c));
    if (d >= 1.0) { o = vec4(bg, 1.0); return; }
    vec3 hdr = texture(uDiffuse, vUv).rgb + texture(uSpecular, vUv).rgb;
    o = vec4(pow(aces(hdr * 0.9), vec3(1.0 / 2.2)), 1.0);
})GLSL"}}, "composite");
    G().glUseProgram(comp);
    G().glUniform1f(0, oh > 0.f ? 1.f : 0.f);
    bindTex(0, tex[0]);
    bindTex(1, tex[1]);
    bindTex(2, tex[2]);
    G().glDrawArrays(GL_TRIANGLES, 0, 3);
    std::vector<unsigned char> px(static_cast<std::size_t>(W) * H * 4);
    G().glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    return fuhglgraphics::screenshot::writePng(path, px.data(), W, H); // bottom-up rows
}

/// @brief Anatomy triptych: skeleton | muscles | skin of a human, meshed from the same
/// skeleton-first body (Anatomy::view), studio-lit with a plain forward shader.
bool renderAnatomy(const char* path, const pg::HumanTraits& traits, unsigned seed, int res) {
    pg::HumanBlueprint bp = pg::deriveHumanBlueprint(traits, seed);
    bp.hair = pg::HairStyle::Bald;
    const pg::Skeleton rest = pg::buildHumanSkeleton(bp);
    // A-pose like the reference sheets: arms ~40 deg out, legs slightly apart
    std::vector<fuhgl::math::Vec3> pose(static_cast<std::size_t>(rest.jointCount()));
    for (int i = 0; i < rest.jointCount(); ++i) pose[static_cast<std::size_t>(i)] = rest.worldPos(i);
    for (int i = 0; i < rest.jointCount(); ++i) {
        int sh = -1;
        for (int j = rest.nodes[static_cast<std::size_t>(i)].parent; j >= 0; j = rest.nodes[static_cast<std::size_t>(j)].parent)
            if (rest.nodes[static_cast<std::size_t>(j)].name == "shoulderL" || rest.nodes[static_cast<std::size_t>(j)].name == "shoulderR") {
                sh = j;
                break;
            }
        float ang = 0.68f; // arms ~40 deg out (reference A-pose)
        if (sh < 0) { // legs ~4 deg apart around the hip joints
            for (int j = rest.nodes[static_cast<std::size_t>(i)].parent; j >= 0; j = rest.nodes[static_cast<std::size_t>(j)].parent)
                if (rest.nodes[static_cast<std::size_t>(j)].name == "hipL" || rest.nodes[static_cast<std::size_t>(j)].name == "hipR") {
                    sh = j;
                    break;
                }
            if (sh < 0) continue;
            ang = 0.07f;
        }
        const fuhgl::math::Vec3 c = rest.worldPos(sh), d = pose[static_cast<std::size_t>(i)] - c;
        const float a = (c.x > 0.f ? 1.f : -1.f) * ang, ca = std::cos(a), sa = std::sin(a);
        pose[static_cast<std::size_t>(i)] = c + fuhgl::math::Vec3{d.x * ca - d.y * sa, d.x * sa + d.y * ca, d.z};
    }
    const pg::Skeleton skel = pg::applyPose(rest, pose);
    const pg::Anatomy an0 = pg::deriveHumanAnatomy(bp);
    const pg::HumanLook look = pg::deriveHumanLook(traits, seed);
    struct Item { fuhgl::render::MeshData mesh; float x; };
    std::vector<Item> items;
    const float spacing = 0.98f * bp.stature;
    const pg::AnatomyView views[3] = {pg::AnatomyView::Skeleton, pg::AnatomyView::Muscles, pg::AnatomyView::Skin};
    for (int k = 0; k < 3; ++k) {
        pg::Anatomy an = an0;
        an.view = views[k];
        pg::SurfaceMasks surf = pg::extractSurface(skel, an, res);
        if (k == 2) {
            pg::HumanLook nude = look;
            nude.nude = true;
            pg::paintHuman(surf, skel, bp, nude, an);
        } else {
            pg::paintAnatomyView(surf, skel, views[k]);
        }
        std::printf("  %s view: %zu vertices\n", k == 0 ? "skeleton" : k == 1 ? "muscle" : "skin", surf.mesh.vertexCount());
        items.push_back({std::move(surf.mesh), (static_cast<float>(k) - 1.f) * spacing});
    }
    const int W = 2100, H = 1000;
    GLuint fbo = 0;
    G().glGenFramebuffers(1, &fbo);
    G().glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    GLuint col = colorTarget(W, H, GL_RGBA16F), dep = 0;
    G().glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, col, 0);
    G().glGenTextures(1, &dep);
    G().glBindTexture(GL_TEXTURE_2D, dep);
    G().glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, W, H, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    G().glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, dep, 0);
    const GLenum b0 = GL_COLOR_ATTACHMENT0;
    G().glDrawBuffers(1, &b0);
    G().glViewport(0, 0, W, H);
    G().glClearColor(0.f, 0.f, 0.f, 0.f);
    G().glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    G().glEnable(GL_DEPTH_TEST);
    const GLuint prog = program({{GL_VERTEX_SHADER, R"GLSL(#version 430 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNrm;
layout(location = 2) in vec3 aCol;
layout(location = 0) uniform mat4 uViewProj;
layout(location = 1) uniform vec3 uOffset;
out vec3 vPos; out vec3 vNrm; out vec3 vCol;
void main() { vPos = aPos + uOffset; vNrm = aNrm; vCol = aCol; gl_Position = uViewProj * vec4(vPos, 1.0); })GLSL"},
                                 {GL_FRAGMENT_SHADER, R"GLSL(#version 430 core
in vec3 vPos; in vec3 vNrm; in vec3 vCol;
layout(location = 2) uniform vec3 uEye;
out vec4 o;
void main() {
    vec3 N = normalize(vNrm), V = normalize(uEye - vPos);
    vec3 L1 = normalize(vec3(-0.4, 0.6, 0.8)), L2 = normalize(vec3(0.6, 0.3, -0.5));
    vec3 c = vCol;
    float d = max(dot(N, L1), 0.0) * 1.0 + max(dot(N, L2), 0.0) * 0.35 + 0.25 * (N.y * 0.5 + 0.5);
    vec3 H = normalize(L1 + V);
    float s = pow(max(dot(N, H), 0.0), 40.0) * 0.18;
    vec3 lin = c * d + vec3(s);
    o = vec4(pow(lin / (1.0 + lin), vec3(1.0 / 2.2)) * 1.25, 1.0);
})GLSL"}}, "anatomy");
    const float h = bp.stature;
    m::Vec3 eye{0.f, 0.52f * h, 4.3f * h}, tgt{0.f, 0.5f * h, 0.f};
    // FUHGL_ANATOMY_CLOSE=<height fraction>[,<x: -1 skeleton, 0 muscles, 1 skin>[,<distance/H>[,<yaw rad>]]]: close-up
    if (const char* cl = std::getenv("FUHGL_ANATOMY_CLOSE")) {
        float fy = 0.75f, fx = 1.f, dist = 1.5f, yaw = 0.f;
        std::sscanf(cl, "%f,%f,%f,%f", &fy, &fx, &dist, &yaw);
        eye = {fx * spacing + std::sin(yaw) * dist * h, fy * h, std::cos(yaw) * dist * h};
        tgt = {fx * spacing, fy * h, 0.f};
    }
    const m::Mat4 vp = m::perspective(0.36f, static_cast<float>(W) / H, 0.1f, 50.f) * m::lookAt(eye, tgt, {0.f, 1.f, 0.f});
    G().glUseProgram(prog);
    G().glUniformMatrix4fv(0, 1, GL_FALSE, vp.m);
    G().glUniform3f(2, eye.x, eye.y, eye.z);
    for (const Item& it : items) {
        GLuint vao = 0;
        G().glGenVertexArrays(1, &vao);
        G().glBindVertexArray(vao);
        buffer(GL_ARRAY_BUFFER, it.mesh.vertices);
        G().glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 44, reinterpret_cast<const void*>(0));
        G().glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 44, reinterpret_cast<const void*>(12));
        G().glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, 44, reinterpret_cast<const void*>(24));
        for (GLuint l = 0; l < 3; ++l) G().glEnableVertexAttribArray(l);
        buffer(GL_ELEMENT_ARRAY_BUFFER, it.mesh.indices);
        G().glUniform3f(1, it.x, 0.f, 0.f);
        G().glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(it.mesh.indices.size()), GL_UNSIGNED_INT, nullptr);
    }
    G().glFinish();
    // background: dark studio grey; composite the HDR target over it
    std::vector<float> px(static_cast<std::size_t>(W) * H * 4);
    G().glReadPixels(0, 0, W, H, GL_RGBA, GL_FLOAT, px.data());
    std::vector<unsigned char> out(static_cast<std::size_t>(W) * H * 4);
    for (std::size_t i = 0; i < static_cast<std::size_t>(W) * H; ++i) {
        const float a = px[i * 4 + 3];
        const float y = static_cast<float>(i / static_cast<std::size_t>(W)) / H;
        const float bg = 0.2f + 0.06f * y;
        for (int c = 0; c < 3; ++c)
            out[i * 4 + static_cast<std::size_t>(c)] =
                static_cast<unsigned char>(std::lround(255.f * std::min(1.f, a > 0.f ? px[i * 4 + static_cast<std::size_t>(c)] : bg)));
        out[i * 4 + 3] = 255;
    }
    return fuhglgraphics::screenshot::writePng(path, out.data(), W, H);
}

m::Mat4 placeAt(float x, float z, float yaw) {
    return m::translate({x, 0.f, z}) * m::toMat4(m::fromAxisAngle(yaw, {0.f, 1.f, 0.f}));
}

} // namespace

int main(int argc, char** argv) {
    const std::string prefix = argc > 1 ? argv[1] : "character";
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    fuhgl::Window window;
    if (!window.create("character_screenshot", 64, 64) || !version().atLeast(4, 3)) {
        std::fprintf(stderr, "character_screenshot: needs a GL >= 4.3 context\n");
        return 2;
    }
    std::printf("GL: %s\n", reinterpret_cast<const char*>(G().glGetString(GL_RENDERER)));

    std::printf("baking characters ...\n");
    pg::HumanTraits woman;
    woman.sex = pg::Sex::Female;
    woman.ageYears = 32.f;
    woman.skinTone = 0.3f;
    woman.hairTone = 0.35f;
    woman.eyeTone = 0.2f;
    pg::HumanTraits man;
    man.sex = pg::Sex::Male;
    man.ageYears = 45.f;
    man.skinTone = 0.55f;
    man.hairTone = 0.8f;
    pg::ZombieParams zp;
    zp.decay = 0.65f;
    zp.seed = 3u;
    pg::Ecology eco;
    eco.bodyMassKg = 35.f;
    if (argc > 2 && std::string(argv[2]) == "anatomy") { // only the anatomy triptychs
        std::printf("anatomy (male):\n");
        if (!renderAnatomy((prefix + "_anatomy_male.png").c_str(), man, 5u, 520)) return 1;
        std::printf("anatomy (female):\n");
        if (!renderAnatomy((prefix + "_anatomy_female.png").c_str(), woman, 11u, 520)) return 1;
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "sheet") { // reference sheets: orthographic front/side/back, A-pose, white
        gOrthoHalfH = 1.f;
        for (const bool male : {true, false}) {
            pg::HumanTraits t = male ? man : woman;
            t.hair = pg::HairStyle::Bald;
            ch::CharacterBakeOptions o;
            o.nude = true;
            const ch::CharacterAsset a = ch::bakeHumanCharacter(t, male ? 5u : 11u, o);
            const std::vector<AssetGpu> g = {uploadAsset(a)};
            const Instance i{&a, "bind", 0.f, {}, m::Mat4{}, 40.f}; // bind pose, arms 40 deg (sheet A-pose), neutral face
            const char* names[3] = {"front", "side", "back"};
            const m::Vec3 dirs[3] = {{0.f, 0.f, 1.f}, {1.f, 0.f, 0.f}, {0.f, 0.f, -1.f}}; // side: facing left
            const m::Vec3 tgt{0.f, 0.9f, 0.f};
            for (int v = 0; v < 3; ++v) {
                const std::string fn = prefix + "_sheet_" + (male ? "m_" : "f_") + names[v] + ".png";
                if (!render(fn.c_str(), 1000, 1100, {i}, g, tgt + dirs[v] * 2.5f, tgt, 15.f, false)) return 1;
            }
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "monsters") { // monster reference sheets: zombie, demon, winged demon
        gOrthoHalfH = 1.f;
        pg::HumanTraits t = man;
        t.ageYears = 35.f;
        t.muscle = 0.7f;
        t.bodyFat = 0.25f;
        t.hair = pg::HairStyle::Bald;
        struct Mon { const char* name; bool zombie; bool wings; };
        const Mon mons[3] = {{"zombie", true, false}, {"demon", false, false}, {"demonw", false, true}};
        const char* only = std::getenv("FUHGL_MONSTER");
        for (const Mon& mo : mons) {
            if (only && std::string(only) != mo.name) continue;
            ch::CharacterBakeOptions o;
            o.lodResolutions = {320};
            o.lodDistances = {1e9f};
            if (!mo.zombie) {
                o.mode.mode = pg::HumanMode::Demon;
                o.mode.strength = 1.f;
                o.mode.wings = mo.wings;
            }
            const ch::CharacterAsset a = ch::bakeHumanCharacter(t, 5u, o, mo.zombie ? &zp : nullptr);
            const std::vector<AssetGpu> g = {uploadAsset(a)};
            const Instance i{&a, "bind", 0.f, {}, m::Mat4{}, 40.f};
            const char* names[4] = {"vorne", "links", "hinten", "schraeg"};
            const m::Vec3 dirs[4] = {{0.f, 0.f, 1.f}, {1.f, 0.f, 0.f}, {0.f, 0.f, -1.f}, {0.7071f, 0.f, 0.7071f}};
            const m::Vec3 tgt{0.f, 0.95f, 0.f};
            for (int v = 0; v < 4; ++v) {
                const std::string fn = prefix + "_" + mo.name + "_" + names[v] + ".png";
                if (!render(fn.c_str(), 900, 1200, {i}, g, tgt + dirs[v] * 2.5f, tgt, 15.f, false)) return 1;
            }
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "builds") { // body build variants side by side (front, A-pose, nude)
        // FUHGL_BUILDS_SET = 1 (sex difference + fat distribution, default) | 2 (frame, muscle, breasts)
        const char* se = std::getenv("FUHGL_BUILDS_SET");
        const int set = se ? std::atoi(se) : 1;
        gOrthoHalfH = 1.f;
        for (const bool male : {true, false}) {
            std::vector<pg::HumanTraits> v(5, male ? man : woman);
            for (pg::HumanTraits& t : v) {
                t.hair = pg::HairStyle::Bald;
                t.ageYears = male ? 30.f : 28.f;
            }
            if (set == 1) {
                v[0].dimorphism = 0.f;
                v[2].dimorphism = 1.5f;
                v[3].bodyFat = 0.85f; v[3].fatDistribution = -1.f;
                v[4].bodyFat = 0.85f; v[4].fatDistribution = 1.f;
            } else {
                v[0].frame = 0.f;
                v[2].frame = 1.f;
                v[3].muscle = 1.f;
                v[4].breastSize = male ? 0.8f : 0.f;
            }
            ch::CharacterBakeOptions o;
            o.nude = true;
            o.lodResolutions = {200};
            o.lodDistances = {1e9f};
            o.headResolutions = {0};
            o.hairStrands = {};
            o.bodyTargets = false;
            o.faceTargets = false;
            o.expressions = false;
            o.correctives = false;
            std::vector<ch::CharacterAsset> assets;
            for (const pg::HumanTraits& t : v) assets.push_back(ch::bakeHumanCharacter(t, male ? 5u : 11u, o));
            std::vector<AssetGpu> g;
            std::vector<Instance> insts;
            for (std::size_t i = 0; i < assets.size(); ++i) g.push_back(uploadAsset(assets[i]));
            for (std::size_t i = 0; i < assets.size(); ++i)
                insts.push_back({&assets[i], "bind", 0.f, {}, placeAt((static_cast<float>(i) - 2.f) * 1.05f, 0.f, 0.f), 40.f});
            const m::Vec3 tgt{0.f, 0.9f, 0.f};
            const std::string fn = prefix + "_builds" + std::to_string(set) + (male ? "_m.png" : "_f.png");
            if (!render(fn.c_str(), 2400, 900, insts, g, tgt + m::Vec3{0.f, 0.f, 2.5f}, tgt, 15.f, false)) return 1;
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "hairfast") { // hairstyles side by side: front, side, back (one LOD, with hair)
        // FUHGL_HAIR_SEED_SHIFT = n shifts the seeds (other individuals); FUHGL_HAIR_AGE overrides the age
        const char* sh = std::getenv("FUHGL_HAIR_SEED_SHIFT");
        const char* ag = std::getenv("FUHGL_HAIR_AGE");
        const unsigned shift = sh ? static_cast<unsigned>(std::atoi(sh)) : 0u;
        struct Cut { bool male; pg::HairStyle style; unsigned seed; float len; float curl; };
        // FUHGL_HAIR_SET = 1 (automatic cuts, default) | 2 (hairLength / hairCurl overrides)
        const char* hset = std::getenv("FUHGL_HAIR_SET");
        const Cut cuts1[5] = {{true, pg::HairStyle::Short, 5u, -1.f, -1.f},  {false, pg::HairStyle::Short, 11u, -1.f, -1.f},
                              {true, pg::HairStyle::Long, 5u, -1.f, -1.f},   {false, pg::HairStyle::Long, 11u, -1.f, -1.f},
                              {false, pg::HairStyle::Long, 12u, -1.f, -1.f}};
        const Cut cuts2[5] = {{true, pg::HairStyle::Short, 5u, 0.02f, 0.f},   {false, pg::HairStyle::Short, 11u, 0.10f, 0.7f},
                              {false, pg::HairStyle::Long, 11u, 0.12f, 0.f},  {false, pg::HairStyle::Long, 12u, 0.30f, 0.85f},
                              {false, pg::HairStyle::Long, 11u, 0.55f, 0.3f}};
        const Cut* cuts = hset && std::atoi(hset) == 2 ? cuts2 : cuts1;
        // FUHGL_HAIR_CUTS = bit mask of the five cuts (default 31), FUHGL_HAIR_VIEWS = bit mask front/side/back (default 7)
        const char* cm = std::getenv("FUHGL_HAIR_CUTS");
        const char* vm = std::getenv("FUHGL_HAIR_VIEWS");
        const int cutMask = cm ? std::atoi(cm) : 31, viewMask = vm ? std::atoi(vm) : 7;
        std::vector<ch::CharacterAsset> assets;
        const auto tBake = std::chrono::steady_clock::now();
        for (int ci = 0; ci < 5; ++ci) {
            if (!(cutMask & (1 << ci))) continue;
            const Cut& c = cuts[ci];
            pg::HumanTraits t = c.male ? man : woman;
            if (ag) t.ageYears = static_cast<float>(std::atof(ag));
            t.hair = c.style;
            t.hairLength = c.len;
            t.hairCurl = c.curl;
            ch::CharacterBakeOptions o;
            o.lodResolutions = {200};
            o.lodDistances = {1e9f};
            o.headResolutions = {260};
            o.hairStrands = {4200};
            o.bodyTargets = false;
            o.faceTargets = false;
            o.expressions = false;
            o.correctives = false;
            assets.push_back(ch::bakeHumanCharacter(t, c.seed + shift, o));
        }
        std::printf("[hairfast] bake %.1f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - tBake).count());
        std::vector<AssetGpu> g;
        for (const ch::CharacterAsset& a : assets) g.push_back(uploadAsset(a));
        const m::Vec3 head = assets[0].skeleton.bindPos[static_cast<std::size_t>(assets[0].skeleton.find("head"))];
        const char* names[3] = {"front", "side", "back"};
        const float yaws[3] = {0.f, -1.5708f, 3.14159f};
        for (int v = 0; v < 3; ++v) {
            if (!(viewMask & (1 << v))) continue;
            std::vector<Instance> insts;
            for (std::size_t i = 0; i < assets.size(); ++i)
                insts.push_back({&assets[i], "idle", 0.f, {}, placeAt((static_cast<float>(i) - 0.5f * static_cast<float>(assets.size() - 1)) * 0.62f, 0.f, yaws[v])});
            const m::Vec3 tgt = head + m::Vec3{0.f, -0.06f, 0.f};
            const std::string fn = prefix + "_hair_" + names[v] + ".png";
            if (!render(fn.c_str(), 2400, 700, insts, g, tgt + m::Vec3{0.f, 0.f, 3.2f}, tgt, 15.f, true)) return 1;
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "agebuilds") { // ages x sexes for one build (FUHGL_BUILD = 0 slim, 1 average, 2 stocky)
        const char* bv = std::getenv("FUHGL_BUILD");
        const int build = bv ? std::atoi(bv) : 1;
        const float fat[3] = {0.12f, 0.35f, 0.8f}, mus[3] = {0.3f, 0.5f, 0.6f}, frm[3] = {0.2f, 0.5f, 0.8f};
        const float ages[5] = {2.f, 8.f, 15.f, 30.f, 70.f};
        std::vector<ch::CharacterAsset> assets;
        for (int sx = 0; sx < 2; ++sx)
            for (float age : ages) {
                pg::HumanTraits t = sx == 0 ? man : woman;
                t.ageYears = age;
                t.bodyFat = fat[build];
                t.muscle = mus[build];
                t.frame = frm[build];
                ch::CharacterBakeOptions o;
                o.lodResolutions = {150};
                o.lodDistances = {1e9f};
                o.headResolutions = {200};
                o.hairStrands = {2500};
                o.bodyTargets = false;
                o.faceTargets = false;
                o.expressions = false;
                o.correctives = false;
                assets.push_back(ch::bakeHumanCharacter(t, 5u + static_cast<unsigned>(sx) * 6u, o));
            }
        std::vector<AssetGpu> g;
        for (const ch::CharacterAsset& a : assets) g.push_back(uploadAsset(a));
        std::vector<Instance> insts;
        for (std::size_t i = 0; i < assets.size(); ++i)
            insts.push_back({&assets[i], "idle", 0.f, {}, placeAt((static_cast<float>(i) - 4.5f) * 0.58f, 0.f, 0.f)});
        const m::Vec3 tgt{0.f, 0.9f, 0.f};
        const std::string fn = prefix + "_agebuilds" + std::to_string(build) + ".png";
        return render(fn.c_str(), 2400, 800, insts, g, tgt + m::Vec3{0.f, 0.f, 7.2f}, tgt, 15.f, true) ? 0 : 1;
    }
    if (argc > 2 && std::string(argv[2]) == "faceset") { // several faces side by side (bald, one LOD): front + side
        // FUHGL_FACES_SET = 1: six seeds with the default variation (FUHGL_FACE_SEX m|f, default f)
        //                 = 2: face sliders at -1 / +1 around the neutral face (FUHGL_FACES_SLIDER = index 0..15)
        const char* sxv = std::getenv("FUHGL_FACE_SEX");
        const char* stv = std::getenv("FUHGL_FACES_SET");
        const char* slv = std::getenv("FUHGL_FACES_SLIDER");
        const bool male = sxv && sxv[0] == 'm';
        const int set = stv ? std::atoi(stv) : 1;
        static constexpr float pg::HumanFace::* kFields[16] = {
            &pg::HumanFace::width,      &pg::HumanFace::length,     &pg::HumanFace::jaw,        &pg::HumanFace::chin,
            &pg::HumanFace::chinWidth,  &pg::HumanFace::cheekbones, &pg::HumanFace::eyeSize,    &pg::HumanFace::eyeSpacing,
            &pg::HumanFace::eyeOpening, &pg::HumanFace::browHeight, &pg::HumanFace::noseLength, &pg::HumanFace::noseWidth,
            &pg::HumanFace::noseBridge, &pg::HumanFace::lipFullness, &pg::HumanFace::mouthWidth, &pg::HumanFace::earSize};
        struct One { pg::HumanTraits t; unsigned seed; };
        std::vector<One> ones;
        for (int i = 0; i < 6; ++i) {
            pg::HumanTraits t = male ? man : woman;
            t.hair = pg::HairStyle::Bald;
            unsigned seed = male ? 5u : 11u;
            if (set == 1) seed += static_cast<unsigned>(i) * 7u;
            else {
                // neutral at index 2; sliders: -1, -0.5, 0, +0.5, +1 and a second row member for variety
                t.faceVariation = 0.f;
                const float vals[6] = {-1.f, -0.5f, 0.f, 0.5f, 1.f, 0.f};
                const int sl = slv ? std::atoi(slv) % 16 : 0;
                t.face.*(kFields[sl]) = vals[i];
            }
            ones.push_back({t, seed});
        }
        std::vector<ch::CharacterAsset> assets;
        for (const One& o1 : ones) {
            ch::CharacterBakeOptions o;
            o.lodResolutions = {120}; // the body is not looked at here
            o.lodDistances = {1e9f};
            o.headResolutions = {260};
            o.hairStrands = {};
            o.bodyTargets = false;
            o.faceTargets = false;
            o.expressions = false;
            o.correctives = false;
            assets.push_back(ch::bakeHumanCharacter(o1.t, o1.seed, o));
        }
        std::vector<AssetGpu> g;
        for (const ch::CharacterAsset& a : assets) g.push_back(uploadAsset(a));
        const m::Vec3 head = assets[0].skeleton.bindPos[static_cast<std::size_t>(assets[0].skeleton.find("head"))];
        const char* names[2] = {"front", "side"};
        const float yaws[2] = {0.f, -1.5708f};
        for (int v = 0; v < 2; ++v) {
            std::vector<Instance> insts;
            for (std::size_t i = 0; i < assets.size(); ++i)
                insts.push_back({&assets[i], "idle", 0.f, {}, placeAt((static_cast<float>(i) - 2.5f) * 0.42f, 0.f, yaws[v])});
            const m::Vec3 tgt = head + m::Vec3{0.f, -0.04f, 0.f};
            const std::string fn = prefix + "_faceset_" + names[v] + ".png";
            if (!render(fn.c_str(), 2400, 640, insts, g, tgt + m::Vec3{0.f, 0.f, 2.6f}, tgt, 15.f, true)) return 1;
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "facefast") { // quick design loop: one LOD, no morph targets, no hair
        // FUHGL_FACE_SEX = m / f (default: both), FUHGL_FACE_AGE overrides the age
        const char* sx = std::getenv("FUHGL_FACE_SEX");
        const char* ag = std::getenv("FUHGL_FACE_AGE");
        const char* fd = std::getenv("FUHGL_FACE_DIST");
        const float dist = fd ? static_cast<float>(std::atof(fd)) : 1.0f;
        for (const bool male : {true, false}) {
            if (sx && (sx[0] == 'm') != male) continue;
            pg::HumanTraits t = male ? man : woman;
            if (ag) t.ageYears = static_cast<float>(std::atof(ag));
            t.hair = pg::HairStyle::Bald;
            ch::CharacterBakeOptions o;
            o.lodResolutions = {260};
            o.lodDistances = {1e9f};
            o.headResolutions = {260};
            o.hairStrands = {};
            o.bodyTargets = false;
            o.faceTargets = false;
            o.expressions = false;
            o.correctives = false;
            const ch::CharacterAsset a = ch::bakeHumanCharacter(t, male ? 5u : 11u, o);
            const m::Vec3 head = a.skeleton.bindPos[static_cast<std::size_t>(a.skeleton.find("head"))];
            const std::vector<AssetGpu> g = {uploadAsset(a)};
            const Instance i{&a, "idle", 0.f, {}, m::Mat4{}};
            const char* names[3] = {"front", "side", "q"};
            const float yaws[3] = {0.f, 1.5708f, 0.6f};
            for (int v = 0; v < 3; ++v) {
                const m::Vec3 eye = head + m::Vec3{-std::sin(yaws[v]) * dist, 0.0f, std::cos(yaws[v]) * dist};
                const std::string fn = prefix + "_face_" + (male ? "m_" : "f_") + names[v] + ".png";
                if (!render(fn.c_str(), 700, 700, {i}, g, eye, head + m::Vec3{0.f, -0.04f, 0.f}, 15.f, true)) return 1;
            }
        }
        return 0;
    }
    if (argc > 2 && std::string(argv[2]) == "faces") { // head close-ups: front, side, 3/4 (bald, like the reference heads)
        for (const bool male : {true, false}) {
            pg::HumanTraits t = male ? man : woman;
            t.hair = pg::HairStyle::Bald;
            const ch::CharacterAsset a = ch::bakeHumanCharacter(t, male ? 5u : 11u);
            const m::Vec3 head = a.skeleton.bindPos[static_cast<std::size_t>(a.skeleton.find("head"))];
            const std::vector<AssetGpu> g = {uploadAsset(a)};
            const Instance i{&a, "idle", 0.f, {}, m::Mat4{}};
            const char* names[3] = {"front", "side", "q"};
            const float yaws[3] = {0.f, 1.3f, 0.6f};
            const char* fd = std::getenv("FUHGL_FACE_DIST");
            const float dist = fd ? static_cast<float>(std::atof(fd)) : 1.9f;
            for (int v = 0; v < 3; ++v) {
                const m::Vec3 eye = head + m::Vec3{-std::sin(yaws[v]) * dist, 0.0f, std::cos(yaws[v]) * dist};
                const std::string fn = prefix + "_face_" + (male ? "m_" : "f_") + names[v] + ".png";
                if (!render(fn.c_str(), 800, 800, {i}, g, eye, head + m::Vec3{0.f, -0.04f, 0.f}, 15.f, true)) return 1;
            }
        }
        return 0;
    }
    const ch::CharacterAsset aWoman = ch::bakeHumanCharacter(woman, 11u);
    const ch::CharacterAsset aMan = ch::bakeHumanCharacter(man, 5u);
    const ch::CharacterAsset aZombie = ch::bakeHumanCharacter(man, 23u, {}, &zp);
    const ch::CharacterAsset aBeast = ch::bakeCreatureCharacter(eco, 7u);

    // portrait: smiling, brows raised (wrinkle maps), LOD0 close-up
    {
        const m::Vec3 head = aWoman.skeleton.bindPos[static_cast<std::size_t>(aWoman.skeleton.find("head"))];
        Instance i{&aWoman, "idle", 0.f, {{"SmileL", 0.8f}, {"SmileR", 0.7f}, {"BrowRaise", 0.7f}}, m::Mat4{}};
        std::printf("portrait:\n");
        const std::vector<AssetGpu> g = {uploadAsset(aWoman)};
        for (const bool sss : {true, false})
            if (!render((prefix + (sss ? "_portrait.png" : "_portrait_nosss.png")).c_str(), 1100, 1100, {i}, g,
                        head + m::Vec3{0.f, 0.02f, 1.3f}, head + m::Vec3{0.f, -0.04f, 0.f}, 15.f, sss)) // frontal
                return 1;
    }
    // male portrait (receding temples, short back and sides), LOD0, neutral
    {
        const m::Vec3 head = aMan.skeleton.bindPos[static_cast<std::size_t>(aMan.skeleton.find("head"))];
        Instance i{&aMan, "idle", 0.f, {}, m::Mat4{}};
        std::printf("male portrait:\n");
        const std::vector<AssetGpu> g = {uploadAsset(aMan)};
        if (!render((prefix + "_portrait_male.png").c_str(), 1100, 1100, {i}, g, head + m::Vec3{0.f, 0.02f, 1.3f},
                    head + m::Vec3{0.f, -0.03f, 0.f}, 15.f, true))
            return 1;
    }
    // lineup: woman idle, man walking (heavier, muscular), zombie lunging, creature walking
    {
        std::vector<Instance> insts = {
            {&aWoman, "idle", 0.3f, {{"SmileL", 0.5f}, {"SmileR", 0.5f}}, placeAt(-1.7f, 0.f, 0.15f)},
            {&aMan, "walk", 0.35f, {{"Weight", 0.4f}, {"Muscle", 0.6f}}, placeAt(-0.55f, 0.f, 0.f)},
            {&aZombie, "attack", 0.45f, {{"JawOpen", 0.8f}, {"Frown", 0.8f}, {"Decay", 0.5f}}, placeAt(0.65f, 0.15f, -0.2f)},
            {&aBeast, "walk", 0.2f, {}, placeAt(2.0f, 0.f, -0.9f)},
        };
        std::printf("lineup:\n");
        const std::vector<AssetGpu> g = {uploadAsset(aWoman), uploadAsset(aMan), uploadAsset(aZombie), uploadAsset(aBeast)};
        if (!render((prefix + "_lineup.png").c_str(), 1600, 860, insts, g, {0.2f, 1.05f, 5.4f}, {0.2f, 0.85f, 0.f}, 33.f, true))
            return 1;
    }
    // anatomy triptychs: skeleton | muscles | skin
    std::printf("anatomy (male):\n");
    if (!renderAnatomy((prefix + "_anatomy_male.png").c_str(), man, 5u, 520)) return 1;
    std::printf("anatomy (female):\n");
    if (!renderAnatomy((prefix + "_anatomy_female.png").c_str(), woman, 11u, 520)) return 1;
    std::printf("wrote %s_portrait.png, %s_lineup.png\n", prefix.c_str(), prefix.c_str());
    return 0;
}
