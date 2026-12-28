// Relief for vertex colours: atlas cells, neutral brightness and the projection of projectDetail().
#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/procedural/detail_materials.hpp>
#include <fuhglgraphics/procedural/mesh_builder.hpp>
#include <fuhglgraphics/render/deferred_renderer.hpp>

#include <algorithm>
#include <cmath>

using namespace fuhglgraphics;
using fuhgl::math::Vec3;

void runDetailMaterialsTests() {
    CHECK(render::DeferredRenderer{}.detailAtlasGrid == procedural::kDetailGrid); // two layers, one number
    const auto atlas = procedural::makeDetailAtlas(64);
    CHECK(atlas.size == 64 * procedural::kDetailGrid);
    for (int m = 0; m < static_cast<int>(procedural::DetailMaterial::Count); ++m) {
        CHECK(procedural::detailMaterialName(static_cast<procedural::DetailMaterial>(m)) != nullptr);
        double sum = 0.;
        int low = 255, high = 0;
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x) {
                const std::size_t i = (static_cast<std::size_t>(m / procedural::kDetailGrid * 64 + y) * static_cast<std::size_t>(atlas.size) + static_cast<std::size_t>(m % procedural::kDetailGrid * 64 + x)) * 4;
                sum += atlas.albedo[i + 1];
                low = std::min<int>(low, atlas.height[i]);
                high = std::max<int>(high, atlas.height[i]);
            }
        CHECK(std::fabs(sum / (64. * 64. * 255.) - procedural::kDetailBrightness) < 0.08); // the vertex colour stays right
        CHECK(m == 0 || m == static_cast<int>(procedural::DetailMaterial::Glow) ? low == 255 : high > low);                                           // every material has relief
    }
    CHECK(procedural::detailMaterialName(procedural::DetailMaterial::Count) == nullptr);

    // a wooden post on a stone slab: two materials, no new triangles, the grain runs up the post
    const Vec3 wood{0.4f, 0.25f, 0.12f}, stone{0.6f, 0.6f, 0.58f};
    procedural::MeshBuilder b;
    b.box({0.f, 0.1f, 0.f}, {1.f, 0.1f, 1.f}, stone * 0.8f);
    b.box({0.f, 1.2f, 0.f}, {0.1f, 1.f, 0.1f}, wood * 1.1f);
    std::vector<fuhgl::render::MeshData> frames{b.data, b.data};
    for (std::size_t v = 0; v < frames[1].vertices.size(); v += 11) frames[1].vertices[v] += 0.5f; // second frame: moved
    procedural::projectDetail(frames, {{wood, procedural::DetailMaterial::Timber}, {stone, procedural::DetailMaterial::Rock}});
    CHECK(frames[0].indices == b.data.indices || frames[0].indices.size() == b.data.indices.size());
    CHECK(frames[0].indices == frames[1].indices);
    bool layers = true, stretched = false;
    for (std::size_t v = 0; v < frames[0].vertices.size(); v += 11) {
        const float* p = &frames[0].vertices[v];
        const bool isWood = p[6] > p[8] * 1.5f;
        layers &= static_cast<int>(std::lround(p[9] / procedural::kDetailStride)) == static_cast<int>(isWood ? procedural::DetailMaterial::Timber : procedural::DetailMaterial::Rock);
        layers &= p[9] == frames[1].vertices[v + 9] && p[10] == frames[1].vertices[v + 10]; // sticks to the surface
        stretched |= isWood && std::fabs(p[10]) > 0.6f;
    }
    CHECK(layers);
    CHECK(stretched);

    // Geometry built independently per animation frame receives a valid material
    // assignment on every frame, without joining or removing any triangles.
    const Vec3 coat{.52f, .29f, .16f};
    procedural::MeshBuilder first, second;
    first.box({0.f, .2f, 0.f}, {.3f, .4f, .5f}, coat);
    second.box({0.f, .3f, 0.f}, {.4f, .5f, .6f}, coat);
    second.box({0.f, .7f, 0.f}, {.12f, .2f, .15f}, coat);
    std::vector<fuhgl::render::MeshData> changing{first.data, second.data};
    procedural::projectDetail(changing, {{coat, procedural::DetailMaterial::Fur}});
    CHECK(changing[0].indices.size() == first.data.indices.size());
    CHECK(changing[1].indices.size() == second.data.indices.size());
    for (const auto& frame : changing) {
        bool correct = true;
        for (std::size_t v = 0; v < frame.vertices.size(); v += fuhgl::render::MeshData::kFloatsPerVertex)
            correct &= std::lround(frame.vertices[v + 9] / procedural::kDetailStride) == static_cast<int>(procedural::DetailMaterial::Fur);
        for (auto index : frame.indices) correct &= index < frame.vertexCount();
        CHECK(correct);
    }
    // Empty frames are harmless and must not suppress relief on other frames.
    std::vector<fuhgl::render::MeshData> sparse{{}, first.data};
    procedural::projectDetail(sparse, {{coat, procedural::DetailMaterial::Wool}});
    CHECK(sparse[0].indices.empty());
    CHECK(sparse[1].indices.size() == first.data.indices.size());
    CHECK(std::lround(sparse[1].vertices[9] / procedural::kDetailStride) == static_cast<int>(procedural::DetailMaterial::Wool));

    const auto track = procedural::makeTrackTextures(128);
    const std::size_t middle = (64u * 128u + 28u) * 4, rim = 64u * 128u * 4;
    CHECK(track.height[middle] + 20 < track.height[rim]); // the ruts are deeper than the verge
    CHECK(procedural::makeTurfTextures(64).normal.size() == 64u * 64u * 4u);
}
