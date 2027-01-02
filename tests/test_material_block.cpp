// Unit tests for the Milestone B2 material blocks (pure CPU: preset mapping, defaults,
// instances/overrides, per-frame staging + deduplication).

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/render/material_block.hpp>

#include <fuhgl/render/material.hpp>
#include <fuhgl/render/materials.hpp>

#include <string>

using namespace fuhglgraphics::render;

void runMaterialBlockTests() {
    // default block = the old "non-preset" uniforms
    const MaterialBlock def;
    CHECK(def.baseColor[0] == 1.f && def.pbr[0] == 0.f && def.pbr[1] == 0.5f && def.pbr[2] == 1.f);
    CHECK(def.flags[0] == 0 && def.flags[1] == 0 && def.flags[2] == 0 && def.optics[1] == 1.5f);
    CHECK(materialBlockFrom(nullptr) == def);
    fuhgl::render::Material custom; // builtinShader = false -> neutral
    CHECK(materialBlockFrom(&custom) == def);

    fuhgl::render::Material red = fuhgl::render::materials::pbr({0.9f, 0.1f, 0.1f}, 0.7f, 0.3f);
    red.emissive = {0.2f, 0.f, 0.f};
    const MaterialBlock rb = materialBlockFrom(&red);
    CHECK(rb.baseColor[0] == 0.9f && rb.baseColor[1] == 0.1f && rb.baseColor[3] == 1.f);
    CHECK(rb.pbr[0] == 0.7f && rb.pbr[1] == 0.3f && rb.emissive[0] == 0.2f);
    CHECK(rb.flags[0] == 0 && rb.flags[2] == 0 && rb.flags[3] == 1 && rb.pbr[3] == 0.f); // no height map
    CHECK(rb != def);

    { // maps of imported models: flags and cutoff travel in the free optics slots
        fuhgl::Texture map;
        fuhgl::render::Material m = fuhgl::render::materials::pbr({1.f, 1.f, 1.f}, 0.f, 0.5f);
        m.emissiveMap = &map;
        m.alphaCutoff = 0.4f;
        CHECK(materialBlockFrom(&m).optics[3] == 1.f && materialBlockFrom(&m).optics[2] == 0.f); // no texture, nothing to cut
        m.albedoTexture = &map;
        m.surfaceMap = &map;
        CHECK(materialBlockFrom(&m).optics[3] == 3.f && materialBlockFrom(&m).optics[2] == 0.4f);
    }
    // instance overrides only what is set
    MaterialInstance inst;
    inst.base = &red;
    inst.setBaseColor(0.f, 1.f, 0.f).setRoughness(0.9f).setTransmission(0.5f).setIor(1.33f).setCustom(1, 2, 3, 4);
    const MaterialBlock ib = inst.block();
    CHECK(ib.baseColor[0] == 0.f && ib.baseColor[1] == 1.f);
    CHECK(ib.pbr[0] == 0.7f && ib.pbr[1] == 0.9f);     // metallic from base, roughness overridden
    CHECK(ib.emissive[0] == 0.2f);                       // not overridden
    CHECK(ib.optics[0] == 0.5f && ib.optics[1] == 1.33f && ib.custom[3] == 4.f);
    MaterialInstance loose; // no base: the fallback (item material) is used
    loose.setMetallic(1.f);
    CHECK(loose.blockFor(&red).baseColor[0] == 0.9f && loose.blockFor(&red).pbr[0] == 1.f);
    CHECK(loose.block().baseColor[0] == 1.f); // no base, no fallback -> neutral + override

    // staging (no GL context: create() not called, upload()/bind() are no-ops)
    MaterialBlockBuffer buf;
    buf.begin();
    CHECK(buf.slotCount() == 1 && buf.block(0) == def);
    fuhgl::render::Material blue = fuhgl::render::materials::pbr({0.1f, 0.1f, 0.9f}, 0.f, 0.5f);
    const int sRed = buf.slotFor(&red);
    CHECK(buf.slotFor(&red) == sRed);            // deduplicated by pointer
    const int sBlue = buf.slotFor(&blue);
    CHECK(sRed == 1 && sBlue == 2);
    CHECK(buf.slotFor(static_cast<const fuhgl::render::Material*>(nullptr)) == 0);
    CHECK(buf.slotFor(&custom) == 0);             // non-preset -> default slot
    const int sInst = buf.slotFor(&inst);
    CHECK(buf.slotFor(&inst) == sInst && buf.block(sInst) == ib);
    const int l1 = buf.slotFor(&loose, &red), l2 = buf.slotFor(&loose, &blue); // per item: no dedup
    CHECK(l1 != l2 && buf.block(l1).baseColor[0] == 0.9f && buf.block(l2).baseColor[2] == 0.9f);
    CHECK(buf.slotFor(static_cast<const MaterialInstance*>(nullptr), &blue) == sBlue);
    CHECK(buf.slotCount() == 6);
    buf.upload(); // no GL: nothing uploaded
    CHECK(buf.bytesUploadedLastFrame() == 0);
    buf.begin();
    CHECK(buf.slotCount() == 1 && buf.slotFor(&blue) == 1); // new frame, fresh slots
    CHECK(std::string(kMaterialBlockGlsl).find("uniform MaterialBlock") != std::string::npos);
    CHECK(std::string(kMaterialBlockGlsl).find("#define uRoughness mPbr.y") != std::string::npos);
}
