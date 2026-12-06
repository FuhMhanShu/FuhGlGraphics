
layout(std140, binding = 2) uniform EyeParams {
    vec4 centerL;   // xyz, eye radius
    vec4 centerR;   // xyz, iris radius
    vec4 irisP;     // pupil, POM depth, cornea IOR, cornea roughness
    vec4 misc;      // limbus width, tearline AO, milkiness
    vec4 sclera;
    vec4 gazeL;
    vec4 gazeR;
};
layout(binding = 2) uniform sampler2D uIrisAlbedo;  // sRGB view: returns linear
layout(binding = 3) uniform sampler2D uIrisHeight;

vec4 qConj(vec4 q) { return vec4(-q.xyz, q.w); }

void main() {
    float eyeR = centerL.w, irisR = centerR.w;
    bool left = distance(vBindPos, centerL.xyz) < distance(vBindPos, centerR.xyz);
    vec3 c = left ? centerL.xyz : centerR.xyz;
    vec4 gaze = left ? gazeL : gazeR;
    // eye-local frame: unit sphere, +Z = gaze
    vec3 p = qRotate(qConj(gaze), (vBindPos - c) / eyeR);
    vec3 n = normalize(p);
    vec3 Vw = normalize(cameraPos.xyz - vWorldPos);
    vec3 Vb = qRotate(qConj(vSkinRot), normalize(transpose(mat3(uModel)) * Vw));
    vec3 Vl = normalize(qRotate(qConj(gaze), Vb));
    float rho = length(p.xy);
    float zPlane = sqrt(max(1.0 - irisR * irisR, 0.0));
    float limbus = p.z > 0.0 ? smoothstep(irisR - misc.x, irisR + misc.x, rho) : 1.0;

    // cornea: refract the view ray into the anterior chamber, hit the iris below the limbus plane
    vec2 uv = vec2(0.5);
    if (limbus < 1.0) {
        vec3 rd = refract(-Vl, n, 1.0 / irisP.z);
        if (rd.z > -1e-3) rd = -n;
        vec3 hit = p + rd * ((p.z - zPlane) / -rd.z);
        uv = hit.xy / (2.0 * irisR) + 0.5;
#ifdef FEATURE_EYE_POM
        // parallax occlusion: march below the plane until the ray passes the iris surface
        const int STEPS = 12;
        vec3 stepV = rd * (irisP.y / -rd.z) / float(STEPS);
        float prevDepth = 0.0, prevH = 1.0 - texture(uIrisHeight, uv).r;
        vec3 pos = hit;
        for (int s = 1; s <= STEPS; ++s) {
            vec3 np = pos + stepV;
            float depth = float(s) / float(STEPS);
            vec2 nuv = np.xy / (2.0 * irisR) + 0.5;
            float hDepth = 1.0 - texture(uIrisHeight, nuv).r;
            if (depth >= hDepth) {
                float a = (prevH - prevDepth) / max((prevH - prevDepth) - (hDepth - depth), 1e-5);
                uv = mix(pos.xy, np.xy, clamp(a, 0.0, 1.0)) / (2.0 * irisR) + 0.5;
                break;
            }
            pos = np;
            uv = nuv;
            prevDepth = depth;
            prevH = hDepth;
        }
#endif
    }
    vec4 ir = texture(uIrisAlbedo, uv);
    vec3 irisCol = mix(ir.rgb, vec3(0.75, 0.78, 0.72), misc.z * 0.85);   // zombie: milky
    vec3 scl = mix(sclera.rgb, vec3(0.70, 0.64, 0.45), misc.z * 0.4);
    scl *= 1.0 - 0.18 * pow(clamp(rho, 0.0, 1.0), 4.0) * step(0.0, p.z);  // darker toward the corners
    float sclMix = max(limbus, 1.0 - ir.a);
    vec3 baseCol = mix(irisCol, scl, sclMix);

    vec3 N = normalize(vNormal);                                     // cornea / sclera surface
    vec3 Ni = bindToWorld(qRotate(gaze, vec3(0.0, 0.0, 1.0)));       // iris plane
    vec3 Nd = normalize(mix(Ni, N, sclMix));
    float NdotV = max(dot(N, Vw), 1e-4);
    float f0c = pow((irisP.z - 1.0) / (irisP.z + 1.0), 2.0);
    float rc = max(irisP.w, 0.02);
    float ao = mix(1.0, vSurface.g * vSurface.g, misc.y);           // tearline / lid occlusion
    float transmit = 1.0 - (f0c + (1.0 - f0c) * pow(1.0 - NdotV, 5.0));

    vec3 diffuse = vec3(0.0), spec = vec3(0.0);
    for (int i = 0; i < lightCount.x; ++i) {
        vec3 L, Lc;
        lightAt(i, vWorldPos, L, Lc);
        diffuse += max(dot(Nd, L), 0.0) / PI * Lc;
        float NdotL = dot(N, L);
        if (NdotL > 0.0) { // clear wet coat over the whole eye
            vec3 H = normalize(Vw + L);
            float NdotH = max(dot(N, H), 0.0), VdotH = max(dot(Vw, H), 0.0);
            spec += F_Schlick(vec3(f0c), VdotH) * D_GGX(NdotH, rc) * V_SmithCorrelated(NdotV, NdotL, rc) * NdotL * Lc;
        }
    }
    diffuse = (diffuse + hemisphere(Nd)) * baseCol * transmit * ao;
    vec2 ab = envBrdf(NdotV, rc);
    spec = (spec + hemisphere(reflect(-Vw, N)) * (f0c * ab.x + ab.y)) * ao;
    oDiffuse = vec4(diffuse, 0.0);
    oSpecular = vec4(spec, 1.0);
    oNormal = vec4(N * 0.5 + 0.5, 1.0);
}
