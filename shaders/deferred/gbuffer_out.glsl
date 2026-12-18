// G-buffer outputs of the geometry pass (gbuffer.frag, impostor.frag).
// Default: six render targets in one pass. WG1: with GBUFFER_SPLIT (devices with fewer than six
// draw buffers / colour attachments, e.g. WebGL 2's guaranteed four) the geometry is drawn twice:
// pass 0 writes albedo/normal/pbr/emissive, pass 1 writes motion/material ID into a second
// framebuffer. main() fills the plain variables; the wrapper copies them to the active targets.
#ifdef GBUFFER_SPLIT
uniform int uGBufferPass; // 0 = albedo/normal/pbr/emissive, 1 = motion/material ID
layout(location = 0) out vec4 oTarget0;
layout(location = 1) out vec4 oTarget1;
layout(location = 2) out vec4 oTarget2;
layout(location = 3) out vec4 oTarget3;
vec4 oAlbedo, oNormal, oPbr, oEmissive, oMatId;
vec2 oMotion;
void gbufferMain();
void main() {
    oAlbedo = oNormal = oPbr = oEmissive = oMatId = vec4(0.0);
    oMotion = vec2(0.0);
    gbufferMain();
    if (uGBufferPass == 0) {
        oTarget0 = oAlbedo;
        oTarget1 = oNormal;
        oTarget2 = oPbr;
        oTarget3 = oEmissive;
    } else {
        oTarget0 = vec4(oMotion, 0.0, 0.0);
        oTarget1 = oMatId;
        oTarget2 = vec4(0.0);
        oTarget3 = vec4(0.0);
    }
}
#define main gbufferMain
#else
layout(location = 0) out vec4 oAlbedo;
layout(location = 1) out vec4 oNormal;
layout(location = 2) out vec4 oPbr;
layout(location = 3) out vec4 oEmissive;
layout(location = 4) out vec2 oMotion;
layout(location = 5) out vec4 oMatId;
#endif
