#version 430 core
// Character skinning VS: pose-space correctives (rest space) + dual quaternion skinning
// (Kavan et al.: sign-aligned linear blend of unit dual quaternions, renormalized -> rigid
// per vertex, no candy-wrapper collapse) or linear blend skinning on far LODs.

struct Vtx { vec4 pos; vec4 nrm; vec4 tan; };
struct DQ { vec4 real; vec4 dual; };

layout(std430, binding = 4) readonly buffer MorphedVertex { Vtx verts[]; };
layout(std430, binding = 5) readonly buffer SkinDQ { DQ dq[]; };
layout(std430, binding = 6) readonly buffer CorrectiveRange { uvec2 cRange[]; };
layout(std430, binding = 7) readonly buffer CorrectiveEntries { uvec4 cEntries[]; };
layout(std430, binding = 8) readonly buffer CorrectiveWeights { float cWeights[]; };

layout(location = 0) in vec2 aUv;
layout(location = 1) in vec4 aColor;    // unorm8 x4
layout(location = 2) in uvec4 aJoints;  // uint16 x4 (glVertexAttribIPointer)
layout(location = 3) in vec4 aWeights;  // unorm16 x4
layout(location = 4) in uvec4 aMeta;    // region, material
layout(location = 5) in vec4 aWrinkle0; // unorm8 x4: wrinkle zone masks 0-3
layout(location = 6) in vec4 aWrinkle1; // unorm8 x4: wrinkle zone masks 4-7
layout(location = 7) in vec4 aSurface;  // unorm8 x4: cavity, AO, translucency, roughness offset

layout(location = 0) uniform mat4 uModel;
layout(location = 1) uniform mat4 uViewProj;
layout(location = 2) uniform uint uFlags;  // 1 = DQS (else LBS), 2 = PSD correctives

out vec3 vWorldPos;
out vec3 vNormal;
out vec4 vTangent;
out vec2 vUv;
out vec4 vColor;
flat out uvec2 vMeta;
out vec3 vBindPos;     // morphed + corrected bind-space position (triplanar detail, wrinkles, eyes)
out vec3 vBindNormal;
out vec4 vSkinRot;     // blended skin rotation (bind -> model), quaternion
out vec4 vWrinkle0;
out vec4 vWrinkle1;
out vec4 vSurface;

vec3 qRotate(vec4 r, vec3 v) { return v + 2.0 * cross(r.xyz, cross(r.xyz, v) + r.w * v); }
vec3 dqTransform(vec4 r, vec4 d, vec3 p) {
    return qRotate(r, p) + 2.0 * (r.w * d.xyz - d.w * r.xyz + cross(r.xyz, d.xyz));
}
vec3 orthoTangent(vec3 t, vec3 n) {
    vec3 o = t - n * dot(n, t);
    float l = length(o);
    if (l < 1e-6) {
        o = cross(n, abs(n.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0));
        l = length(o);
    }
    return o / l;
}
vec3 safeNormalize(vec3 v) {
    float l = length(v);
    return l > 1e-10 ? v / l : vec3(0.0, 1.0, 0.0);
}

void main() {
    Vtx v = verts[gl_VertexID];
    vec3 p = v.pos.xyz;
    vec3 n = v.nrm.xyz;
    vec3 t = v.tan.xyz;

    // 1. pose-space deformation: correctives in rest space, before skinning
    if ((uFlags & 2u) != 0u) {
        uvec2 r = cRange[gl_VertexID];
        for (uint k = r.x; k < r.x + r.y; ++k) {
            uvec4 e = cEntries[k];
            float w = cWeights[e.w];
            if (w == 0.0) continue;
            vec2 a = unpackHalf2x16(e.x);
            vec2 c = unpackHalf2x16(e.y);
            vec2 d = unpackHalf2x16(e.z);
            p += w * vec3(a, c.x);
            n += w * vec3(c.y, d);
        }
        n = safeNormalize(n);
        t = orthoTangent(t, n);
    }

    vBindPos = p;
    vBindNormal = n;

    // 2. skinning (the blended rotation is needed by both paths for vSkinRot)
    vec4 r0 = dq[aJoints.x].real;
    vec4 br = vec4(0.0), bd = vec4(0.0);
    for (int k = 0; k < 4; ++k) {
        float w = aWeights[k];
        if (w == 0.0) continue;
        DQ q = dq[aJoints[k]];
        if (dot(q.real, r0) < 0.0) w = -w;
        br += w * q.real;
        bd += w * q.dual;
    }
    float len = length(br);
    br /= len;
    bd /= len;
    vSkinRot = br;
    if ((uFlags & 1u) != 0u) {
        p = dqTransform(br, bd, p);
        n = qRotate(br, n);
        t = qRotate(br, t);
    } else {
        vec3 sp = vec3(0.0), sn = vec3(0.0), st = vec3(0.0);
        for (int k = 0; k < 4; ++k) {
            float w = aWeights[k];
            if (w == 0.0) continue;
            DQ q = dq[aJoints[k]];
            sp += w * dqTransform(q.real, q.dual, p);
            sn += w * qRotate(q.real, n);
            st += w * qRotate(q.real, t);
        }
        p = sp;
        n = sn;
        t = st;
    }
    n = safeNormalize(n);
    t = orthoTangent(t, n);

    vec4 world = uModel * vec4(p, 1.0);
    mat3 nm = transpose(inverse(mat3(uModel)));
    vWorldPos = world.xyz;
    vNormal = normalize(nm * n);
    vTangent = vec4(normalize(mat3(uModel) * t), v.tan.w < 0.0 ? -1.0 : 1.0);
    vUv = aUv;
    vColor = aColor;
    vMeta = aMeta.xy;
    vWrinkle0 = aWrinkle0;
    vWrinkle1 = aWrinkle1;
    vSurface = aSurface;
    gl_Position = uViewProj * world;
}
