#version 330 core
in vec2 vUV;
uniform sampler2D uSrc;
out vec4 FragColor;
void main() { FragColor = texture(uSrc, vUV); }
