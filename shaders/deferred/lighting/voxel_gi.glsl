// P7 voxel cone tracing (render/voxel_gi.hpp has the CPU twins): shared by the lighting pass
// and the light injection compute pass (which traces last frame's volume for the bounce).
uniform int uVxEnabled;
#ifndef FEW_SAMPLERS
uniform sampler3D uVxRadiance; // premultiplied outgoing radiance + coverage, mipmapped
#endif
uniform vec4 uVxGrid;          // origin xyz, extent w [m]
uniform vec4 uVxParams;        // voxel size, diffuse tan(half angle), cone length [m], normal offset [voxels]
uniform float uVxLevels;       // mip count
uniform vec4 uVxShade;         // intensity, occlusion, specular, -

// one cone: front-to-back compositing, step = half the footprint (>= half a voxel); the
// coverage of a sample is corrected for the step length (a' = 1 - (1 - a)^(step / diameter))
vec4 vxCone(vec3 p, vec3 d, float tanHalf, float maxDist) {
    float vs = uVxParams.x;
    vec4 acc = vec4(0.0);
    float t = vs;
    for (int i = 0; i < 48; ++i) {
        if (t >= maxDist || acc.a >= 0.97) break;
        float diam = max(vs, 2.0 * tanHalf * t);
        vec3 uvw = (p + d * t - uVxGrid.xyz) / uVxGrid.w;
        if (any(lessThan(uvw, vec3(0.0))) || any(greaterThan(uvw, vec3(1.0)))) break;
        float lod = min(log2(diam / vs), uVxLevels - 1.0);
#ifdef FEW_SAMPLERS
        vec4 s = vec4(0.0); // uVxEnabled stays 0
#else
        vec4 s = textureLod(uVxRadiance, uvw, lod);
#endif
        float step = max(0.5 * diam, 0.5 * vs);
        if (s.a > 1e-4) {
            float a = 1.0 - pow(max(1.0 - s.a, 0.0), step / diam);
            s = vec4(s.rgb * (a / s.a), a);
        }
        acc += (1.0 - acc.a) * s;
        t += step;
    }
    return acc;
}
// 6 cones around n (1 along n, 5 at 60 degrees; weights pi/4 and 3pi/20 sum to pi):
// rgb = irradiance, a = occlusion 0..1
vec4 vxDiffuse(vec3 p, vec3 n) {
    vec3 up = abs(n.y) < 0.95 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 t = normalize(cross(up, n));
    vec3 b = cross(n, t);
    float tanHalf = uVxParams.y, maxDist = uVxParams.z;
    vec4 c = vxCone(p, n, tanHalf, maxDist);
    vec3 E = c.rgb * 0.78539816;
    float occ = c.a * 0.78539816;
    for (int i = 0; i < 5; ++i) {
        float a = 6.2831853 * float(i) / 5.0;
        vec3 d = normalize(t * (0.8660254 * cos(a)) + b * (0.8660254 * sin(a)) + n * 0.5);
        vec4 ci = vxCone(p, d, tanHalf, maxDist);
        E += ci.rgb * 0.47123890;
        occ += ci.a * 0.47123890;
    }
    return vec4(E, occ * 0.31830989);
}
// 1 inside, fading to 0 over the outer 20 % toward the volume edge (CPU twin voxelEdgeFade)
float vxFade(vec3 p) {
    float hx = 0.5 * uVxGrid.w;
    vec3 d = abs(p - (uVxGrid.xyz + vec3(hx)));
    float m = max(d.x, max(d.y, d.z)) / hx;
    return smoothstep(0.0, 1.0, clamp((1.0 - m) / 0.2, 0.0, 1.0));
}
