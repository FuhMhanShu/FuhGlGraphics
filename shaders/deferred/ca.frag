#version 330 core
in vec2 vUV;
uniform sampler2D uSrc;      // unit 0: upscaled HDR
uniform int uCaEnabled;
uniform float uCaStrength;   // uv offset at the frame corner (r^2 = 0.5)
uniform vec2 uCaCenter;      // usually the frame center (0.5, 0.5)
out vec4 FragColor;
void main() {
    vec3 c = texture(uSrc, vUV).rgb;
    if (uCaEnabled != 1) { FragColor = vec4(c, 1.0); return; }
    vec2 dir = vUV - uCaCenter;
    float r2 = dot(dir, dir);
    float k = uCaStrength * r2 * 2.0; // 0 at the center, uCaStrength at the corners
    vec3 col;
    col.r = texture(uSrc, clamp(vUV + dir * k, 0.0, 1.0)).r;
    col.g = c.g;
    col.b = texture(uSrc, clamp(vUV - dir * k, 0.0, 1.0)).b;
    FragColor = vec4(col, 1.0);
}
