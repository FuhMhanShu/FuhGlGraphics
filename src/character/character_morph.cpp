// Character pipeline, step 1 runtime: blendshape morphing (SIMD CPU path, vertex-major GPU
// packing + GLSL compute shader + its CPU emulation) and joint retargeting.

#include <fuhglgraphics/character/character_morph.hpp>

#include "character_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#if defined(__AVX2__) && defined(__FMA__)
#include <immintrin.h>
#define FUHGL_MORPH_AVX2 1
#elif defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#include <emmintrin.h>
#define FUHGL_MORPH_SSE2 1
#elif defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#define FUHGL_MORPH_NEON 1
#endif

namespace fuhglgraphics::character {

using fuhgl::math::Mat4;
using fuhgl::math::Quat;
using fuhgl::math::Vec3;
using fuhgl::math::Vec4;

namespace {

/// @brief y[i] += a * x[i] for i in [0, n) (unaligned x/y allowed).
void axpy(float* y, const float* x, float a, std::uint32_t n) {
    std::uint32_t i = 0;
#if defined(FUHGL_MORPH_AVX2)
    const __m256 va = _mm256_set1_ps(a);
    for (; i + 8 <= n; i += 8)
        _mm256_storeu_ps(y + i, _mm256_fmadd_ps(va, _mm256_loadu_ps(x + i), _mm256_loadu_ps(y + i)));
#elif defined(FUHGL_MORPH_SSE2)
    const __m128 va = _mm_set1_ps(a);
    for (; i + 4 <= n; i += 4)
        _mm_storeu_ps(y + i, _mm_add_ps(_mm_loadu_ps(y + i), _mm_mul_ps(va, _mm_loadu_ps(x + i))));
#elif defined(FUHGL_MORPH_NEON)
    const float32x4_t va = vdupq_n_f32(a);
    for (; i + 4 <= n; i += 4) vst1q_f32(y + i, vmlaq_f32(vld1q_f32(y + i), va, vld1q_f32(x + i)));
#endif
    for (; i < n; ++i) y[i] += a * x[i];
}

/// @brief Normalizes (x, y, z) in place for [0, n); zero vectors become (0, 1, 0).
void normalize3(float* x, float* y, float* z, std::uint32_t n) {
    for (std::uint32_t i = 0; i < n; ++i) {
        const float l2 = x[i] * x[i] + y[i] * y[i] + z[i] * z[i];
        if (l2 > 1e-20f) {
            const float inv = 1.f / std::sqrt(l2);
            x[i] *= inv; y[i] *= inv; z[i] *= inv;
        } else {
            x[i] = 0.f; y[i] = 1.f; z[i] = 0.f;
        }
    }
}

/// @brief Gram-Schmidt: tangent orthogonal to the (unit) normal, keeps handedness.
Vec4 orthoTangent(const Vec4& t, const Vec3& n) {
    Vec3 tv{t.x, t.y, t.z};
    tv = tv - n * fuhgl::math::dot(n, tv);
    float l = fuhgl::math::length(tv);
    if (l < 1e-6f) { // tangent collapsed onto the normal: any perpendicular axis
        tv = fuhgl::math::cross(n, std::fabs(n.y) < 0.9f ? Vec3{0.f, 1.f, 0.f} : Vec3{1.f, 0.f, 0.f});
        l = fuhgl::math::length(tv);
    }
    tv = tv / l;
    return {tv.x, tv.y, tv.z, t.w < 0.f ? -1.f : 1.f};
}

void copyBase(const MeshStreams& m, std::uint32_t b, std::uint32_t e, MorphedMesh& out) {
    const std::size_t bytes = static_cast<std::size_t>(e - b) * sizeof(float);
    std::memcpy(out.px.data() + b, m.px.data() + b, bytes);
    std::memcpy(out.py.data() + b, m.py.data() + b, bytes);
    std::memcpy(out.pz.data() + b, m.pz.data() + b, bytes);
    std::memcpy(out.nx.data() + b, m.nx.data() + b, bytes);
    std::memcpy(out.ny.data() + b, m.ny.data() + b, bytes);
    std::memcpy(out.nz.data() + b, m.nz.data() + b, bytes);
}

void finishRange(const MeshStreams& m, std::uint32_t b, std::uint32_t e, MorphedMesh& out) {
    normalize3(out.nx.data() + b, out.ny.data() + b, out.nz.data() + b, e - b);
    for (std::uint32_t v = b; v < e; ++v)
        out.tangent[v] = orthoTangent(m.tangent[v], {out.nx[v], out.ny[v], out.nz[v]});
}

} // namespace

// --- CPU morphing -----------------------------------------------------------------------

void MorphedMesh::resize(std::uint32_t n) {
    vertexCount = n;
    px.resize(n); py.resize(n); pz.resize(n);
    nx.resize(n); ny.resize(n); nz.resize(n);
    tangent.resize(n);
}

std::vector<ActiveMorph> gatherActiveMorphs(const std::vector<MorphTargetInfo>& targets,
                                            const std::vector<float>& weights, float epsilon) {
    std::vector<ActiveMorph> act;
    const std::size_t n = std::min(targets.size(), weights.size());
    act.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        const float w = fuhgl::math::clamp(weights[i], targets[i].minWeight, targets[i].maxWeight);
        if (std::fabs(w) > epsilon) act.push_back({static_cast<std::uint32_t>(i), w});
    }
    return act;
}

void applyMorphsRange(const CharacterLod& lod, const std::vector<ActiveMorph>& active,
                      std::uint32_t begin, std::uint32_t end, MorphedMesh& out) {
    const MeshStreams& m = lod.mesh;
    end = std::min(end, m.vertexCount);
    if (begin >= end) return;
    copyBase(m, begin, end, out);
    const MorphDeltas& d = lod.morphs;
    for (const ActiveMorph& a : active) {
        if (a.target >= d.ranges.size()) continue;
        const MorphRange& r = d.ranges[a.target];
        if (r.count == 0) continue;
        const float w = a.weight;
        if (r.storage == MorphStorage::Dense) {
            const std::uint32_t o = r.offset + begin, n = end - begin;
            axpy(out.px.data() + begin, d.dpx.data() + o, w, n);
            axpy(out.py.data() + begin, d.dpy.data() + o, w, n);
            axpy(out.pz.data() + begin, d.dpz.data() + o, w, n);
            axpy(out.nx.data() + begin, d.dnx.data() + o, w, n);
            axpy(out.ny.data() + begin, d.dny.data() + o, w, n);
            axpy(out.nz.data() + begin, d.dnz.data() + o, w, n);
        } else {
            const std::uint32_t* first = d.vertex.data() + r.offset;
            const std::uint32_t* last = first + r.count;
            const std::uint32_t* it = std::lower_bound(first, last, begin);
            for (; it != last && *it < end; ++it) {
                const std::size_t k = static_cast<std::size_t>(it - d.vertex.data());
                const std::uint32_t v = *it;
                out.px[v] += w * d.dpx[k];
                out.py[v] += w * d.dpy[k];
                out.pz[v] += w * d.dpz[k];
                out.nx[v] += w * d.dnx[k];
                out.ny[v] += w * d.dny[k];
                out.nz[v] += w * d.dnz[k];
            }
        }
    }
    finishRange(m, begin, end, out);
}

void applyMorphs(const CharacterLod& lod, const std::vector<ActiveMorph>& active, MorphedMesh& out) {
    out.resize(lod.mesh.vertexCount);
    applyMorphsRange(lod, active, 0, lod.mesh.vertexCount, out);
}

void applyMorphsReference(const CharacterLod& lod, const std::vector<ActiveMorph>& active, MorphedMesh& out) {
    const MeshStreams& m = lod.mesh;
    out.resize(m.vertexCount);
    copyBase(m, 0, m.vertexCount, out);
    const MorphDeltas& d = lod.morphs;
    for (const ActiveMorph& a : active) {
        if (a.target >= d.ranges.size()) continue;
        const MorphRange& r = d.ranges[a.target];
        for (std::uint32_t k = r.offset; k < r.offset + r.count; ++k) {
            const std::uint32_t v = d.vertex[k];
            out.px[v] += a.weight * d.dpx[k];
            out.py[v] += a.weight * d.dpy[k];
            out.pz[v] += a.weight * d.dpz[k];
            out.nx[v] += a.weight * d.dnx[k];
            out.ny[v] += a.weight * d.dny[k];
            out.nz[v] += a.weight * d.dnz[k];
        }
    }
    finishRange(m, 0, m.vertexCount, out);
}

const char* morphSimdPath() {
#if defined(FUHGL_MORPH_AVX2)
    return "avx2+fma";
#elif defined(FUHGL_MORPH_SSE2)
    return "sse2";
#elif defined(FUHGL_MORPH_NEON)
    return "neon";
#else
    return "scalar";
#endif
}

// --- half floats ------------------------------------------------------------------------

std::uint16_t floatToHalf(float f) {
    std::uint32_t x;
    std::memcpy(&x, &f, 4);
    const std::uint32_t sign = (x >> 16) & 0x8000u;
    const std::uint32_t absx = x & 0x7FFFFFFFu;
    if (absx >= 0x7F800000u) // inf / nan
        return static_cast<std::uint16_t>(sign | 0x7C00u | (absx > 0x7F800000u ? 0x200u : 0u));
    if (absx >= 0x477FF000u) return static_cast<std::uint16_t>(sign | 0x7C00u); // overflow -> inf
    if (absx < 0x38800000u) { // subnormal half (or zero)
        if (absx < 0x33000000u) return static_cast<std::uint16_t>(sign);
        const std::uint32_t e = absx >> 23;
        const std::uint32_t mant = (absx & 0x7FFFFFu) | 0x800000u;
        const std::uint32_t shift = 126u - e;          // 14 + (113 - e) - 1
        std::uint32_t h = mant >> (shift);
        const std::uint32_t rem = mant & ((1u << shift) - 1u);
        const std::uint32_t half = 1u << (shift - 1u);
        if (rem > half || (rem == half && (h & 1u))) ++h;
        return static_cast<std::uint16_t>(sign | h);
    }
    std::uint32_t h = ((absx - 0x38000000u) >> 13);
    const std::uint32_t rem = absx & 0x1FFFu;
    if (rem > 0x1000u || (rem == 0x1000u && (h & 1u))) ++h;
    return static_cast<std::uint16_t>(sign | h);
}

float halfToFloat(std::uint16_t h) {
    const std::uint32_t sign = static_cast<std::uint32_t>(h & 0x8000u) << 16;
    std::uint32_t e = (h >> 10) & 0x1Fu;
    std::uint32_t m = h & 0x3FFu;
    std::uint32_t x;
    if (e == 0) {
        if (m == 0) {
            x = sign;
        } else { // subnormal: normalize
            e = 113u;
            while ((m & 0x400u) == 0) { m <<= 1; --e; }
            m &= 0x3FFu;
            x = sign | (e << 23) | (m << 13);
        }
    } else if (e == 31) {
        x = sign | 0x7F800000u | (m << 13);
    } else {
        x = sign | ((e + 112u) << 23) | (m << 13);
    }
    float f;
    std::memcpy(&f, &x, 4);
    return f;
}

// --- GPU packing ------------------------------------------------------------------------

std::size_t GpuMorphBuffers::byteSize() const {
    return (baseVertex.size() + vertexRange.size() + entries.size()) * 4u + targetCount * 4u;
}

namespace detail {

void packVertexMajor(const CharacterLod& lod, const std::vector<int>& slotOfTarget,
                     std::vector<std::uint32_t>& vertexRange, std::vector<std::uint32_t>& entries) {
    const MeshStreams& m = lod.mesh;
    const MorphDeltas& d = lod.morphs;
    const auto nonZero = [&](std::size_t k) {
        return floatToHalf(d.dpx[k]) != 0 || floatToHalf(d.dpy[k]) != 0 || floatToHalf(d.dpz[k]) != 0 ||
               floatToHalf(d.dnx[k]) != 0 || floatToHalf(d.dny[k]) != 0 || floatToHalf(d.dnz[k]) != 0;
    };
    const std::size_t nt = std::min(slotOfTarget.size(), d.ranges.size());
    std::vector<std::uint32_t> counts(m.vertexCount, 0u);
    for (std::size_t t = 0; t < nt; ++t) {
        if (slotOfTarget[t] < 0) continue;
        const MorphRange& r = d.ranges[t];
        for (std::uint32_t k = r.offset; k < r.offset + r.count; ++k)
            if (nonZero(k)) ++counts[d.vertex[k]];
    }
    vertexRange.assign(static_cast<std::size_t>(m.vertexCount) * 2u, 0u);
    std::uint32_t total = 0;
    for (std::uint32_t v = 0; v < m.vertexCount; ++v) {
        vertexRange[v * 2u] = total;
        vertexRange[v * 2u + 1u] = counts[v];
        total += counts[v];
    }
    entries.assign(static_cast<std::size_t>(total) * 4u, 0u);
    std::vector<std::uint32_t> fill(m.vertexCount, 0u);
    const auto pack2 = [](float a, float c) {
        return static_cast<std::uint32_t>(floatToHalf(a)) | (static_cast<std::uint32_t>(floatToHalf(c)) << 16);
    };
    for (std::size_t t = 0; t < nt; ++t) { // target-ascending order inside each vertex
        if (slotOfTarget[t] < 0) continue;
        const MorphRange& r = d.ranges[t];
        for (std::uint32_t k = r.offset; k < r.offset + r.count; ++k) {
            if (!nonZero(k)) continue;
            const std::uint32_t v = d.vertex[k];
            const std::size_t e = (static_cast<std::size_t>(vertexRange[v * 2u]) + fill[v]++) * 4u;
            entries[e] = pack2(d.dpx[k], d.dpy[k]);
            entries[e + 1] = pack2(d.dpz[k], d.dnx[k]);
            entries[e + 2] = pack2(d.dny[k], d.dnz[k]);
            entries[e + 3] = static_cast<std::uint32_t>(slotOfTarget[t]);
        }
    }
}

} // namespace detail

GpuMorphBuffers packMorphsForGpu(const CharacterLod& lod, std::uint32_t targetCount) {
    const MeshStreams& m = lod.mesh;
    GpuMorphBuffers b;
    b.vertexCount = m.vertexCount;
    b.targetCount = targetCount;
    b.baseVertex.resize(static_cast<std::size_t>(m.vertexCount) * 12u);
    for (std::uint32_t v = 0; v < m.vertexCount; ++v) {
        float* o = &b.baseVertex[static_cast<std::size_t>(v) * 12u];
        o[0] = m.px[v]; o[1] = m.py[v]; o[2] = m.pz[v]; o[3] = 1.f;
        o[4] = m.nx[v]; o[5] = m.ny[v]; o[6] = m.nz[v]; o[7] = 0.f;
        o[8] = m.tangent[v].x; o[9] = m.tangent[v].y; o[10] = m.tangent[v].z; o[11] = m.tangent[v].w;
    }
    std::vector<int> slots(targetCount);
    for (std::uint32_t t = 0; t < targetCount; ++t) slots[t] = static_cast<int>(t);
    detail::packVertexMajor(lod, slots, b.vertexRange, b.entries);
    return b;
}

void emulateGpuMorph(const GpuMorphBuffers& buf, const std::vector<float>& weights, MorphedMesh& out) {
    out.resize(buf.vertexCount);
    const auto lo = [](std::uint32_t u) { return halfToFloat(static_cast<std::uint16_t>(u & 0xFFFFu)); };
    const auto hi = [](std::uint32_t u) { return halfToFloat(static_cast<std::uint16_t>(u >> 16)); };
    for (std::uint32_t v = 0; v < buf.vertexCount; ++v) {
        const float* b = &buf.baseVertex[static_cast<std::size_t>(v) * 12u];
        Vec3 p{b[0], b[1], b[2]}, n{b[4], b[5], b[6]};
        const std::uint32_t off = buf.vertexRange[v * 2u], cnt = buf.vertexRange[v * 2u + 1u];
        for (std::uint32_t k = off; k < off + cnt; ++k) {
            const std::uint32_t* e = &buf.entries[static_cast<std::size_t>(k) * 4u];
            const float w = e[3] < weights.size() ? weights[e[3]] : 0.f;
            if (w == 0.f) continue;
            p += Vec3{lo(e[0]), hi(e[0]), lo(e[1])} * w;
            n += Vec3{hi(e[1]), lo(e[2]), hi(e[2])} * w;
        }
        const float nl = fuhgl::math::length(n);
        n = nl > 1e-10f ? n / nl : Vec3{0.f, 1.f, 0.f};
        out.px[v] = p.x; out.py[v] = p.y; out.pz[v] = p.z;
        out.nx[v] = n.x; out.ny[v] = n.y; out.nz[v] = n.z;
        out.tangent[v] = orthoTangent({b[8], b[9], b[10], b[11]}, n);
    }
}

const char* morphComputeShaderGlsl() {
    return R"GLSL(#version 430 core
// Character morph pass: V = V_base + sum w_i dV_i, N = normalize(N_base + sum w_i dN_i),
// T = Gram-Schmidt(T_base, N). One invocation per vertex, vertex-major CSR (no atomics).
layout(local_size_x = 64) in;

struct Vtx { vec4 pos; vec4 nrm; vec4 tan; };

layout(std430, binding = 0) readonly buffer BaseVertex { Vtx baseV[]; };
layout(std430, binding = 1) readonly buffer VertexRange { uvec2 ranges[]; };
layout(std430, binding = 2) readonly buffer MorphEntries { uvec4 entries[]; };
layout(std430, binding = 3) readonly buffer Weights { float weights[]; };
layout(std430, binding = 4) writeonly buffer OutVertex { Vtx outV[]; };

layout(location = 0) uniform uint uVertexCount;

void main() {
    uint v = gl_GlobalInvocationID.x;
    if (v >= uVertexCount) return;
    Vtx b = baseV[v];
    vec3 p = b.pos.xyz;
    vec3 n = b.nrm.xyz;
    uvec2 r = ranges[v];
    for (uint k = r.x; k < r.x + r.y; ++k) {
        uvec4 e = entries[k];
        float w = weights[e.w];
        if (w == 0.0) continue;
        vec2 a = unpackHalf2x16(e.x);
        vec2 c = unpackHalf2x16(e.y);
        vec2 d = unpackHalf2x16(e.z);
        p += w * vec3(a, c.x);
        n += w * vec3(c.y, d);
    }
    float nl = length(n);
    n = nl > 1e-10 ? n / nl : vec3(0.0, 1.0, 0.0);
    vec3 t = b.tan.xyz - n * dot(n, b.tan.xyz);
    float tl = length(t);
    if (tl < 1e-6) {
        t = cross(n, abs(n.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0));
        tl = length(t);
    }
    t /= tl;
    outV[v].pos = vec4(p, 1.0);
    outV[v].nrm = vec4(n, 0.0);
    outV[v].tan = vec4(t, b.tan.w < 0.0 ? -1.0 : 1.0);
}
)GLSL";
}

// --- joint retargeting ------------------------------------------------------------------

void regressJoints(const JointRegressor& reg, const float* px, const float* py, const float* pz,
                   std::vector<Vec3>& joints) {
    const std::size_t nj = reg.offset.empty() ? 0 : reg.offset.size() - 1;
    joints.assign(nj, Vec3{0.f, 0.f, 0.f});
    for (std::size_t j = 0; j < nj; ++j) {
        double x = 0.0, y = 0.0, z = 0.0;
        for (std::uint32_t k = reg.offset[j]; k < reg.offset[j + 1]; ++k) {
            const std::uint32_t v = reg.vertex[k];
            const double w = reg.weight[k];
            x += w * px[v]; y += w * py[v]; z += w * pz[v];
        }
        joints[j] = {static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)};
    }
}

void retargetSkeleton(const CharacterAsset& asset, const std::vector<ActiveMorph>& active, SkeletonData& out) {
    out = asset.skeleton;
    const std::size_t nj = asset.skeleton.jointCount();
    if (asset.jointDeltas.size() < asset.morphTargets.size() * nj) return;
    for (const ActiveMorph& a : active) {
        if (a.target >= asset.morphTargets.size()) continue;
        for (std::size_t j = 0; j < nj; ++j) out.bindPos[j] += asset.jointDelta(a.target, j) * a.weight;
    }
    out.updateBindData();
}

void retargetSkeleton(const SkeletonData& base, const std::vector<Vec3>& joints, SkeletonData& out) {
    out = base;
    if (joints.size() == base.jointCount()) out.bindPos = joints;
    out.updateBindData();
}

void sampleRetargetedClip(const SkeletonData& authored, const SkeletonData& target,
                          const CharacterClip& cc, float time, JointPose& out) {
    const std::size_t n = target.jointCount();
    out.pos.assign(n, Vec3{0.f, 0.f, 0.f});
    out.rot.assign(n, Quat{});
    if (n == 0 || authored.jointCount() != n) return;
    const anim::AnimationClip& clip = cc.clip;
    float t = time;
    if (clip.duration > 0.f) {
        t = cc.loop ? std::fmod(std::fmax(0.f, time), clip.duration)
                    : fuhgl::math::clamp(time, 0.f, clip.duration);
    }
    const float ay = authored.bindPos[0].y, ty = target.bindPos[0].y;
    const float s = ay > 1e-4f && ty > 1e-4f ? ty / ay : 1.f;
    for (std::size_t i = 0; i < n; ++i) {
        const anim::TrsChannel* ch = nullptr;
        if (i < clip.channels.size() && clip.channels[i].nodeName == target.names[i]) {
            ch = &clip.channels[i];
        } else {
            for (const anim::TrsChannel& c : clip.channels)
                if (c.nodeName == target.names[i]) { ch = &c; break; }
        }
        Vec3 lt = target.bindLocal[i];
        Quat lr{};
        if (ch) {
            Vec3 ct = authored.bindLocal[i], sc{1.f, 1.f, 1.f};
            Quat cr{};
            anim::sampleChannel(*ch, t, ct, cr, sc);
            if (!ch->translations.empty()) lt = target.bindLocal[i] + (ct - authored.bindLocal[i]) * s;
            if (!ch->rotations.empty()) lr = cr;
        }
        const int p = target.parent[i];
        if (p >= 0) {
            out.pos[i] = out.pos[static_cast<std::size_t>(p)] + out.rot[static_cast<std::size_t>(p)] * lt;
            out.rot[i] = fuhgl::math::normalize(out.rot[static_cast<std::size_t>(p)] * lr);
        } else {
            out.pos[i] = lt;
            out.rot[i] = fuhgl::math::normalize(lr);
        }
    }
}

void skinningPalette(const SkeletonData& skel, const JointPose& pose, std::vector<Mat4>& matrices,
                     std::vector<DualQuat>* dualQuats) {
    const std::size_t n = std::min(skel.jointCount(), pose.pos.size());
    matrices.resize(n);
    if (dualQuats) dualQuats->resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        matrices[i] = fuhgl::math::translate(pose.pos[i]) * fuhgl::math::toMat4(pose.rot[i]) * skel.inverseBind[i];
        if (dualQuats) {
            DualQuat dq = DualQuat::fromRotationTranslation(pose.rot[i], pose.pos[i]) * skel.inverseBindDQ[i];
            if (i > 0 && fuhgl::math::dot(dq.real, (*dualQuats)[0].real) < 0.f) {
                dq.real = dq.real * -1.f;
                dq.dual = dq.dual * -1.f;
            }
            (*dualQuats)[i] = dq;
        }
    }
}

void skinMorphedLbs(const MeshStreams& lodMesh, const MorphedMesh& morphed,
                    const std::vector<Mat4>& palette, MorphedMesh& out) {
    const std::uint32_t n = std::min(lodMesh.vertexCount, morphed.vertexCount);
    out.resize(n);
    for (std::uint32_t v = 0; v < n; ++v) {
        float m[16] = {0.f};
        const SkinInfluence& s = lodMesh.skin[v];
        for (int k = 0; k < 4; ++k) {
            const float w = s.weightF(k);
            const std::size_t j = s.joint[static_cast<std::size_t>(k)];
            if (w <= 0.f || j >= palette.size()) continue;
            for (int c = 0; c < 16; ++c) m[c] += w * palette[j].m[c];
        }
        const float x = morphed.px[v], y = morphed.py[v], z = morphed.pz[v];
        out.px[v] = m[0] * x + m[4] * y + m[8] * z + m[12];
        out.py[v] = m[1] * x + m[5] * y + m[9] * z + m[13];
        out.pz[v] = m[2] * x + m[6] * y + m[10] * z + m[14];
        const float a = morphed.nx[v], b = morphed.ny[v], c = morphed.nz[v];
        Vec3 nn{m[0] * a + m[4] * b + m[8] * c, m[1] * a + m[5] * b + m[9] * c, m[2] * a + m[6] * b + m[10] * c};
        const float l = fuhgl::math::length(nn);
        nn = l > 1e-10f ? nn / l : Vec3{0.f, 1.f, 0.f};
        out.nx[v] = nn.x; out.ny[v] = nn.y; out.nz[v] = nn.z;
        const Vec4& t = morphed.tangent[v];
        Vec3 tt{m[0] * t.x + m[4] * t.y + m[8] * t.z, m[1] * t.x + m[5] * t.y + m[9] * t.z,
                m[2] * t.x + m[6] * t.y + m[10] * t.z};
        out.tangent[v] = orthoTangent({tt.x, tt.y, tt.z, t.w}, nn);
    }
}

} // namespace fuhglgraphics::character
