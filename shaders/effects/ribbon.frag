#version 330 core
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
    float edge = 1.0 - smoothstep(0.65, 1.0, abs(vUv.y * 2.0 - 1.0));
    fragColor = vec4(vColor.rgb, vColor.a * edge);
#ifdef RIBBON_TEXTURE
    fragColor *= texture(uRibbonTexture, vUv);
#endif
}
