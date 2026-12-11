#version 330 core
in vec2 vUV;
uniform samplerCube uSkyCube;   // unit kTextureUnitSkyCube (16)
uniform int uUseSkyCube;
uniform mat4 uInvViewProj;      // mirrored camera viewProj inverse
uniform vec3 uCamPos;           // mirrored eye
uniform vec3 uSkyTop;
uniform vec3 uSkyBottom;
uniform vec3 uSunDir;
uniform vec3 uSunColor;
uniform float uSunCos;
uniform float uSkyScale;        // weather: the static (daytime) sky dims at night / under clouds
out vec4 FragColor;
void main() {
    vec4 fp = uInvViewProj * vec4(vUV * 2.0 - 1.0, 1.0, 1.0);
    vec3 ray = normalize(fp.xyz / fp.w - uCamPos);
    vec3 sky = ((uUseSkyCube == 1) ? texture(uSkyCube, ray).rgb
                                   : mix(uSkyBottom, uSkyTop, clamp(vUV.y, 0.0, 1.0))) * uSkyScale;
    sky += uSunColor * smoothstep(uSunCos, 1.0, dot(ray, uSunDir));
    FragColor = vec4(sky, 0.0); // alpha 0 = open sky (the water shader mirrors the sharp cubemap there)
}
