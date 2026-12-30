#version 330 core
layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec4 aColor;
layout(location = 2) in vec2 aUv;
uniform mat4 uViewProj;
// Textured and sampler-free programs must agree on their shared position
// and interpolants even when the linker eliminates unused UV components.
invariant gl_Position;
invariant out vec4 vColor;
invariant out vec2 vUv;
void main() {
    gl_Position = uViewProj * vec4(aPosition, 1.0);
    vColor = aColor;
    vUv = aUv;
}
