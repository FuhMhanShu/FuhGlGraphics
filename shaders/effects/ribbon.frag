#version 330 core
// Where available, prevent contraction/reassociation of the shared edge
// calculation when separately linking textured and sampler-free variants.
#if !defined(GL_ES) && __VERSION__ >= 330 && defined(GL_ARB_gpu_shader5)
#extension GL_ARB_gpu_shader5 : enable
#define RIBBON_PRECISE precise
#elif !defined(RIBBON_PRECISE)
#define RIBBON_PRECISE
#endif
// Desktop GLSL requires matching invariant interface qualifiers. ESSL
// permits invariant only on the producing stage's outputs.
#ifdef GL_ES
in vec4 vColor;
in vec2 vUv;
#else
invariant in vec4 vColor;
invariant in vec2 vUv;
#endif
layout(location = 0) out vec4 fragColor;
#ifdef RIBBON_SCENE_DEPTH
uniform sampler2D uSceneDepth;
#endif
#ifdef RIBBON_TEXTURE
uniform sampler2D uRibbonTexture;
#endif
void main() {
#ifdef RIBBON_SCENE_DEPTH
    // The viewport and scene depth use the same internal pixel coordinates
    // and jittered projection. No sampling from the active HDR attachment.
    if (gl_FragCoord.z > texelFetch(uSceneDepth, ivec2(gl_FragCoord.xy), 0).r)
        discard;
#endif
    RIBBON_PRECISE float edge = 1.0 - smoothstep(0.65, 1.0, abs(vUv.y * 2.0 - 1.0));
    RIBBON_PRECISE vec4 baseColor = vec4(vColor.rgb, vColor.a * edge);
#ifdef RIBBON_TEXTURE
    // A fully white texel is the identity operation, including alpha.
    // Return the common base color directly rather than multiplying it.
    vec4 texel = texture(uRibbonTexture, vUv);
    if (any(notEqual(texel, vec4(1.0)))) {
        fragColor = baseColor * texel;
        return;
    }
#endif
    fragColor = baseColor;
}
