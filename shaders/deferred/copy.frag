#version 330 core
in vec2 vUV;
uniform sampler2D uSrc;
uniform int uExactPixels;
out vec4 FragColor;
void main() {
    // Same-size transparent HDR targets need an exact texel copy. Interpolated
    // UVs can round slightly away from the texel center at non-power-of-two
    // sizes; do not filter opaque pixels when no transparent fragment survives.
    FragColor = uExactPixels != 0
        ? texelFetch(uSrc, ivec2(gl_FragCoord.xy), 0)
        : texture(uSrc, vUV);
}
