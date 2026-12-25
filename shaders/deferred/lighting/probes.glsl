
#ifndef FEW_SAMPLERS
uniform sampler3D uProbe0; // unit 17 (kFirstTextureUnit)
uniform sampler3D uProbe1; // 18
uniform sampler3D uProbe2; // 19
uniform sampler3D uProbe3; // 20
uniform sampler3D uProbe4; // 21
uniform sampler3D uProbe5; // 22
uniform sampler3D uProbe6; // 23
#endif
uniform int uProbesEnabled;
uniform vec3 uProbeMin;      // grid min corner (world)
uniform vec3 uProbeCellInv;  // 1 / cell size (world per probe step)
uniform vec3 uProbeMaxCoord; // dims - 1 (for clamping the grid coords)
uniform float uProbeStrength;
// irradiance E(n) = sum_l A_l c_lm Y_lm(n) from the packed SH L2 coefficients
#ifdef FEW_SAMPLERS
vec3 probeIrradiance(vec3 worldPos, vec3 N) { return vec3(0.0); } // uProbesEnabled stays 0
#else
vec3 probeIrradiance(vec3 worldPos, vec3 N) {
    vec3 g = clamp((worldPos - uProbeMin) * uProbeCellInv, vec3(0.0), uProbeMaxCoord);
    vec3 uvw = (g + 0.5) / (uProbeMaxCoord + 1.0);
    vec4 t0 = texture(uProbe0, uvw);
    vec4 t1 = texture(uProbe1, uvw);
    vec4 t2 = texture(uProbe2, uvw);
    vec4 t3 = texture(uProbe3, uvw);
    vec4 t4 = texture(uProbe4, uvw);
    vec4 t5 = texture(uProbe5, uvw);
    vec4 t6 = texture(uProbe6, uvw);
    vec3 c0 = t0.xyz;
    vec3 c1 = vec3(t0.w, t1.x, t1.y);
    vec3 c2 = vec3(t1.z, t1.w, t2.x);
    vec3 c3 = vec3(t2.y, t2.z, t2.w);
    vec3 c4 = t3.xyz;
    vec3 c5 = vec3(t3.w, t4.x, t4.y);
    vec3 c6 = vec3(t4.z, t4.w, t5.x);
    vec3 c7 = vec3(t5.y, t5.z, t5.w);
    vec3 c8 = t6.xyz;
    const float A0 = 3.14159265, A1 = 2.09439510, A2 = 0.78539816;
    return c0 * (A0 * 0.28209479)
         + c1 * (A1 * 0.48860251 * N.y)
         + c2 * (A1 * 0.48860251 * N.z)
         + c3 * (A1 * 0.48860251 * N.x)
         + c4 * (A2 * 1.09254843 * N.x * N.y)
         + c5 * (A2 * 1.09254843 * N.y * N.z)
         + c6 * (A2 * 0.31539157 * (3.0 * N.z * N.z - 1.0))
         + c7 * (A2 * 1.09254843 * N.x * N.z)
         + c8 * (A2 * 0.54627422 * (N.x * N.x - N.y * N.y));
}
#endif
