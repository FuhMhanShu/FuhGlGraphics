
in vec2 vUv;
out vec4 o;
layout(binding = 0) uniform sampler2D uDiffuse;  // rgb diffuse radiance, a = width / max width
layout(binding = 1) uniform sampler2D uDepth;    // hardware depth
layout(binding = 2) uniform sampler2D uNormal;   // world normal * 0.5 + 0.5
layout(location = 0) uniform vec2 uDir;          // (1,0) horizontal, (0,1) vertical
layout(location = 1) uniform vec2 uNearFar;
layout(location = 2) uniform float uProjScale;   // 1 / tan(fovY / 2)
layout(location = 3) uniform float uAspect;      // width / height
layout(location = 4) uniform vec4 uKernel[SSSS_N];

float linearDepth(vec2 uv) {
    float z = texture(uDepth, uv).r * 2.0 - 1.0;
    return 2.0 * uNearFar.x * uNearFar.y / (uNearFar.y + uNearFar.x - z * (uNearFar.y - uNearFar.x));
}

void main() {
    vec4 cM = texture(uDiffuse, vUv);
    float width = cM.a * SSSS_MAX_WIDTH;
    if (width <= 0.0) { o = cM; return; }               // not skin / far LOD
    float dM = linearDepth(vUv);
    vec3 nM = normalize(texture(uNormal, vUv).xyz * 2.0 - 1.0);
    // world-space scatter width projected at this depth, in uv (x corrected by the aspect)
    vec2 stepUv = uDir * (0.5 * uProjScale * width / dM) / SSSS_RANGE;
    stepUv.x /= uAspect;
    vec3 acc = cM.rgb * uKernel[0].rgb;
    for (int i = 1; i < SSSS_N; ++i) {
        vec2 uv = vUv + uKernel[i].a * stepUv;
        vec4 c = texture(uDiffuse, uv);
        float d = linearDepth(uv);
        vec3 n = normalize(texture(uNormal, uv).xyz * 2.0 - 1.0);
        // follow the surface: reject samples across depth steps, other surface orientations
        // and non-scattering pixels (no bleeding into eyes, hair, clothes, background)
        float reject = clamp(abs(d - dM) / (0.5 * width), 0.0, 1.0);
        reject = max(reject, 1.0 - smoothstep(0.5, 0.9, dot(n, nM)));
        reject = max(reject, c.a > 0.0 ? 0.0 : 1.0);
        acc += uKernel[i].rgb * mix(c.rgb, cM.rgb, reject);
    }
    o = vec4(acc, cM.a);
}
