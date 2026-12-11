#version 330 core
// P4 impostors: one camera-facing quad per far instance (G-buffer pass)
layout(location = 0) in vec3 aPos;            // quad corner, x/y in -1..1
layout(location = 4) in mat4 aInstanceModel;  // instance world transform
uniform mat4 uViewProj;
uniform vec3 uCamPos;
uniform vec4 uImpSphere;  // object-space bounding sphere of the baked mesh
uniform int uImpViews;
out vec3 vWorldPos;
out vec2 vCorner;
flat out ivec2 vViews;
flat out float vBlend;
flat out mat3 vRot;       // instance rotation (unit scale)
flat out vec4 vToCamR;    // xyz: horizontal direction toward the camera, w: world radius
void main() {
    mat4 M = aInstanceModel;
    vec3 C = (M * vec4(uImpSphere.xyz, 1.0)).xyz;
    float s = length(M[0].xyz);
    float r = uImpSphere.w * s;
    vec3 toCam = uCamPos - C;
    vec2 h = toCam.xz;
    float lh = length(h);
    vec3 dirH = lh > 1e-4 ? vec3(h.x / lh, 0.0, h.y / lh) : vec3(0.0, 0.0, 1.0);
    vec3 right = vec3(dirH.z, 0.0, -dirH.x); // cross(up, dirH)
    vec3 wp = C + right * (aPos.x * r) + vec3(0.0, aPos.y * r, 0.0);
    mat3 R = mat3(M) / max(s, 1e-6);
    vRot = R;
    vToCamR = vec4(dirH, r);
    // view selection in the instance frame (twin of impostorView())
    vec3 local = transpose(R) * dirH;
    float a = atan(local.x, local.z);
    if (a < 0.0) a += 6.2831853;
    float f = a / 6.2831853 * float(uImpViews);
    float fl = floor(f);
    int i0 = int(fl) % uImpViews;
    vViews = ivec2(i0, (i0 + 1) % uImpViews);
    vBlend = f - fl;
    vCorner = aPos.xy;
    vWorldPos = wp;
    gl_Position = uViewProj * vec4(wp, 1.0);
}
