#version 330 core
in vec4 vColor;
in vec2 vUv;
layout(location = 0) out vec4 fragColor;
void main() {
    float edge = 1.0 - smoothstep(0.65, 1.0, abs(vUv.y * 2.0 - 1.0));
    fragColor = vec4(vColor.rgb, vColor.a * edge);
}
