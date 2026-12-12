// Geo import step 1: heightmap decoding (gray16 / gray8 / Terrarium / Terrain-RGB / raw float32),
// sidecar JSON, square fitting and the generateWorld() integration.

#include "png_fixture.hpp"
#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/io/png.hpp>
#include <fuhglgraphics/procedural/heightmap_import.hpp>
#include <fuhglgraphics/procedural/worldgen.hpp>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>

using namespace fuhglgraphics;
using fuhglgraphicstest::PngSampleImage;
using fuhglgraphicstest::buildPng;

namespace {

void testPngGray16() {
    PngSampleImage img;
    img.width = 3;
    img.height = 2;
    img.colorType = 0;
    img.bitDepth = 16;
    img.samples = {0, 1, 256, 1000, 40000, 65535};
    img.filterType = 4;
    const std::vector<unsigned char> bytes = buildPng(img);
    io::PngDecoder dec;
    CHECK(dec.decode(bytes.data(), bytes.size()));
    CHECK(dec.gray16().size() == 6u);
    if (dec.gray16().size() == 6u) {
        CHECK(dec.gray16()[1] == 1);
        CHECK(dec.gray16()[3] == 1000);
        CHECK(dec.gray16()[5] == 65535);
    }
    CHECK(dec.image().rgba[5 * 4] == 255); // 8-bit image unchanged (high byte)
    // other formats leave gray16() empty
    img.bitDepth = 8;
    img.samples = {0, 1, 2, 3, 4, 5};
    const std::vector<unsigned char> b8 = buildPng(img);
    CHECK(dec.decode(b8.data(), b8.size()));
    CHECK(dec.gray16().empty());
}

void testGray16Range() {
    PngSampleImage img;
    img.width = 2;
    img.height = 2;
    img.colorType = 0;
    img.bitDepth = 16;
    img.samples = {0, 65535, 32768, 16384};
    const std::vector<unsigned char> bytes = buildPng(img);
    procedural::HeightmapImportOptions opt;
    opt.minMeters = 500.f;
    opt.maxMeters = 3500.f;
    procedural::ImportedHeightmap hm;
    std::string err;
    CHECK(procedural::decodeHeightmap(bytes.data(), bytes.size(), opt, hm, &err));
    CHECK(hm.valid());
    CHECK_NEAR(hm.meters[0], 500.f, 1e-3);
    CHECK_NEAR(hm.meters[1], 3500.f, 1e-3);
    CHECK_NEAR(hm.meters[2], 500.f + 32768.f * 3000.f / 65535.f, 1e-2);
    CHECK_NEAR(hm.minMeters, 500.f, 1e-3);
    CHECK_NEAR(hm.maxMeters, 3500.f, 1e-3);
    CHECK_NEAR(hm.sample(0.5f, 0.f), 2000.f, 1e-2); // bilinear along the top row
}

void testTerrariumAndTerrainRgb() {
    // Terrarium: m = R*256 + G + B/256 - 32768 -> 0 m, 2962 m, -10 m (sea floor)
    PngSampleImage img;
    img.width = 3;
    img.height = 1 + 1;
    img.colorType = 2;
    img.bitDepth = 8;
    const int m2962 = 2962 + 32768;
    img.samples = {128, 0, 0, m2962 >> 8, m2962 & 255, 0, 127, 246, 0,
                   128, 0, 0, 128, 0, 0, 128, 0, 0};
    std::vector<unsigned char> bytes = buildPng(img);
    procedural::HeightmapImportOptions opt; // Auto: RGB -> Terrarium
    procedural::ImportedHeightmap hm;
    CHECK(procedural::decodeHeightmap(bytes.data(), bytes.size(), opt, hm));
    CHECK_NEAR(hm.meters[0], 0.f, 1e-3);
    CHECK_NEAR(hm.meters[1], 2962.f, 1e-3);
    CHECK_NEAR(hm.meters[2], -10.f, 1e-3);

    // Terrain-RGB: m = -10000 + (R*65536 + G*256 + B) * 0.1 -> 100 m
    const int v = 101000; // (100 + 10000) / 0.1
    img.samples = {v >> 16, (v >> 8) & 255, v & 255, 1, 134, 160, 1, 134, 160,
                   1, 134, 160, 1, 134, 160, 1, 134, 160};
    bytes = buildPng(img);
    opt.encoding = procedural::HeightEncoding::TerrainRgb;
    CHECK(procedural::decodeHeightmap(bytes.data(), bytes.size(), opt, hm));
    CHECK_NEAR(hm.meters[0], 100.f, 1e-2);
}

void testRawFloatAndNoData() {
    const float values[6] = {10.f, 20.f, -32768.f, 40.f, 50.f, 60.f};
    std::vector<unsigned char> bytes(sizeof values);
    for (int i = 0; i < 6; ++i) { // little-endian on every host
        std::uint32_t bits = 0;
        std::memcpy(&bits, &values[i], 4);
        for (int b = 0; b < 4; ++b) bytes[static_cast<std::size_t>(i * 4 + b)] = static_cast<unsigned char>(bits >> (8 * b));
    }
    procedural::HeightmapImportOptions opt;
    opt.encoding = procedural::HeightEncoding::RawFloat32;
    opt.rawWidth = 3;
    opt.rawHeight = 2;
    procedural::ImportedHeightmap hm;
    std::string err;
    CHECK(procedural::decodeHeightmap(bytes.data(), bytes.size(), opt, hm, &err));
    CHECK_NEAR(hm.meters[2], 10.f, 1e-6); // void filled with the lowest valid sample
    CHECK_NEAR(hm.minMeters, 10.f, 1e-6);
    CHECK_NEAR(hm.maxMeters, 60.f, 1e-6);
    opt.rawWidth = 4; // size mismatch -> clear error
    CHECK(!procedural::decodeHeightmap(bytes.data(), bytes.size(), opt, hm, &err));
    CHECK(err.find("raw32") != std::string::npos);
    CHECK(!procedural::decodeHeightmap(nullptr, 0, opt, hm, &err));
}

void testSidecarFile() {
    PngSampleImage img;
    img.width = 4;
    img.height = 4;
    img.colorType = 0;
    img.bitDepth = 16;
    for (int i = 0; i < 16; ++i) img.samples.push_back(i * 4369); // 0 .. 65535
    const std::vector<unsigned char> bytes = buildPng(img);
    const std::string base = "fuhgl_test_heightmap_import";
    {
        std::ofstream f(base + ".png", std::ios::binary);
        f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        std::ofstream j(base + ".json");
        j << "{\"encoding\":\"gray16\",\"minMeters\":100,\"maxMeters\":1600,\"metersPerPixel\":30,"
             "\"attribution\":\"test data\"}";
    }
    procedural::ImportedHeightmap hm;
    std::string err;
    CHECK(procedural::loadHeightmapFile(base + ".png", {}, hm, &err));
    CHECK_NEAR(hm.minMeters, 100.f, 1e-3);
    CHECK_NEAR(hm.maxMeters, 1600.f, 1e-3);
    CHECK_NEAR(hm.metersPerPixel, 30.f, 1e-6);
    CHECK(hm.attribution == "test data");
    CHECK(!procedural::loadHeightmapFile(base + "_missing.png", {}, hm, &err));
    std::remove((base + ".png").c_str());
    std::remove((base + ".json").c_str());
    procedural::HeightEncoding e{};
    CHECK(procedural::heightEncodingFromName("Terrarium", e) && e == procedural::HeightEncoding::Terrarium);
    CHECK(!procedural::heightEncodingFromName("tiff", e));
}

/// A synthetic DEM: a cone peak of 1000 m rising from a 200 m plain, 6 x 4 samples wide.
std::shared_ptr<procedural::ImportedHeightmap> coneDem(int w, int h, float metersPerPixel) {
    auto hm = std::make_shared<procedural::ImportedHeightmap>();
    hm->width = w;
    hm->height = h;
    hm->metersPerPixel = metersPerPixel;
    hm->meters.resize(static_cast<std::size_t>(w) * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float dx = (static_cast<float>(x) - 0.5f * (w - 1)) / (0.5f * (h - 1));
            const float dy = (static_cast<float>(y) - 0.5f * (h - 1)) / (0.5f * (h - 1));
            const float r = std::sqrt(dx * dx + dy * dy);
            hm->meters[static_cast<std::size_t>(x) + static_cast<std::size_t>(w) * y] =
                200.f + 800.f * std::max(0.f, 1.f - r);
        }
    hm->minMeters = 200.f;
    hm->maxMeters = 1000.f;
    return hm;
}

void testFit() {
    const auto hm = coneDem(81, 41, 25.f); // non-square -> centered 41x41 crop, 1000 m wide
    const procedural::ImportedTerrainFit fit = procedural::fitImportedTerrain(*hm, 33, 200.f, 1.f, 0.f, 18.f);
    CHECK(fit.grid == 33);
    CHECK(fit.normalized.size() == 33u * 33u);
    CHECK_NEAR(fit.normalized[16 + 33 * 16], 1.f, 1e-4); // peak at the center
    CHECK_NEAR(fit.unitsPerMeter, 200.f / 1000.f, 1e-5);
    CHECK_NEAR(fit.heightScale, (fit.maxMeters - fit.minMeters) * 0.2f, 1e-3); // real proportions
    CHECK(fit.waterLevel == 0.f); // sea level 0 m is below the whole crop
    const procedural::ImportedTerrainFit wet = procedural::fitImportedTerrain(*hm, 33, 200.f, 2.f, 600.f, 18.f);
    CHECK(wet.waterLevel > 0.f && wet.waterLevel < 1.f);
    CHECK_NEAR(wet.heightScale, fit.heightScale * 2.f, 1e-3);
    auto noSpacing = coneDem(21, 21, 0.f);
    const procedural::ImportedTerrainFit fb = procedural::fitImportedTerrain(*noSpacing, 17, 200.f, 1.f, 0.f, 18.f);
    CHECK_NEAR(fb.heightScale, 18.f, 1e-5); // unknown spacing -> terrainHeight
}

void testGenerateWorldOnImport() {
    auto hm = coneDem(65, 65, 10.f); // 640 m wide
    procedural::WorldGenParams p = procedural::importedTerrainParams(hm, 7u);
    p.terrainGrid = 65;
    p.worldSize = 200.f;
    p.stopAfter = procedural::WorldStage::Climate;
    const procedural::GeneratedWorld w = procedural::generateWorld(p);
    CHECK(w.gridW == 65 && w.gridH == 65);
    // the measured relief is kept exactly (no erosion/terracing/rivers in the preset)
    CHECK_NEAR(w.heightmap[32 + 65 * 32], 1.f, 1e-5);
    CHECK_NEAR(w.heightmap[0], 0.f, 1e-5);
    CHECK_NEAR(w.heightScale, 800.f * 200.f / 640.f, 1e-2);
    CHECK_NEAR(w.heightAt(0.f, 0.f), w.heightScale, 1e-2);
    CHECK(w.waterLevelWorld == 0.f);
    CHECK(w.splatmap.size() == 65u * 65u * 4u); // later stages ran on the imported terrain
    // deterministic, and independent of the noise seed for the terrain itself
    const procedural::GeneratedWorld again = procedural::generateWorld(p);
    CHECK(again.heightmap == w.heightmap);
    p.seed = 99u;
    const procedural::GeneratedWorld other = procedural::generateWorld(p);
    CHECK(other.heightmap == w.heightmap);
    // a full run (settlements, vegetation, life) completes on imported terrain
    p.stopAfter = procedural::WorldStage::Done;
    p.treeCount = 20;
    p.bushCount = 20;
    p.settlementCount = 1;
    const procedural::GeneratedWorld full = procedural::generateWorld(p);
    CHECK(!full.cancelled);
    CHECK(full.splatmap.size() == 65u * 65u * 4u);
}

} // namespace

void runHeightmapImportTests() {
    testPngGray16();
    testGray16Range();
    testTerrariumAndTerrainRgb();
    testRawFloatAndNoData();
    testSidecarFile();
    testFit();
    testGenerateWorldOnImport();
}
