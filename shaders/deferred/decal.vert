#version 330 core
layout(location = 0) in vec3 aPos; // unit box in [-1,1]
uniform mat4 uViewProj;
uniform mat4 uDecalWorld;
uniform vec3 uHalfExtents;
out vec3 vLocal;
void main() {
    vLocal = aPos;
    vec4 wp = uDecalWorld * vec4(aPos * uHalfExtents, 1.0);
    gl_Position = uViewProj * wp;
}
