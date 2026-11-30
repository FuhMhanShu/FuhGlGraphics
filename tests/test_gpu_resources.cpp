// Unit tests for the Milestone A4 GPU resource registry (pure CPU: records, RAII handles,
// category stats/peaks, size estimates, reports, thread safety).

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/gpu/gpu_resources.hpp>

#include <string>
#include <thread>
#include <vector>

using namespace fuhglgraphics::gpu;

void runGpuResourceTests() {
    // --- size estimates ---
    CHECK(textureBytes(0x881A, 100, 50) == 100u * 50u * 8u);              // RGBA16F
    CHECK(textureBytes(0x8058, 4, 4, 1, 3) == (16u + 4u + 1u) * 4u);       // RGBA8 + 2 mips
    CHECK(textureBytes(0x8058, 10, 10, 6) == 600u * 4u);                   // cube
    CHECK(textureBytes(0x8058, 10, 10, 1, 1, 4) == 400u * 4u);             // 4x MSAA
    CHECK(textureBytes(0x8058, 10, 10, 1, 1, 1) == 400u);                  // samples 1 = single
    CHECK(std::string(categoryName(ResourceCategory::PostGraph)) == "postgraph");

    // --- registry + RAII ---
    GpuResourceRegistry reg;
    CHECK(reg.liveCount() == 0 && reg.totalBytes() == 0);
    {
        TrackedResource a = trackBytes(reg, "a", ResourceCategory::GBuffer, 1000);
        TrackedResource b = trackBytes(reg, "b", ResourceCategory::GBuffer, 500);
        TrackedResource c = trackBytes(reg, "c", ResourceCategory::Shadow, 200, ResourceKind::Aggregate,
                                       Lifetime::Transient);
        CHECK(reg.liveCount() == 3);
        CHECK(reg.totalBytes() == 1700);
        CHECK(reg.stats(ResourceCategory::GBuffer).bytes == 1500 && reg.stats(ResourceCategory::GBuffer).count == 2);
        ResourceRecord rc;
        CHECK(reg.find(c.id(), rc) && rc.name == "c" && rc.lifetime == Lifetime::Transient);
        c.setBytes(800); // grow -> peak
        CHECK(reg.totalBytes() == 2300 && reg.peakBytes() == 2300);
        c.setBytes(100);
        CHECK(reg.totalBytes() == 1600 && reg.peakBytes() == 2300);
        CHECK(reg.stats(ResourceCategory::Shadow).peakBytes == 800);
        // move keeps one registration
        TrackedResource moved = std::move(a);
        CHECK(!a && moved && reg.liveCount() == 3);
        moved = std::move(b); // assigning releases the old one
        CHECK(reg.liveCount() == 2 && reg.totalBytes() == 600);
        // snapshot keeps creation order
        const std::vector<ResourceRecord> snap = reg.snapshot();
        CHECK(snap.size() == 2 && snap[0].name == "b" && snap[1].name == "c");
        CHECK(snap[0].serial < snap[1].serial);
        const std::string txt = formatGpuMemory(reg);
        CHECK(txt.find("gbuffer") != std::string::npos && txt.find("shadow") != std::string::npos);
        const std::string js = gpuMemoryToJson(reg);
        CHECK(js.find("\"liveCount\":2") != std::string::npos);
        CHECK(js.find("\"name\":\"c\",\"category\":\"shadow\",\"kind\":\"aggregate\",\"lifetime\":\"transient\"") !=
              std::string::npos);
    }
    CHECK(reg.liveCount() == 0 && reg.totalBytes() == 0); // all handles gone -> nothing leaks
    CHECK(reg.peakBytes() == 2300 && reg.createdCount() == 3);
    reg.resetPeaks();
    CHECK(reg.peakBytes() == 0 && reg.stats(ResourceCategory::Shadow).peakBytes == 0);
    TrackedResource none;
    none.reset();
    none.setBytes(5); // no-op on an empty handle
    CHECK(reg.liveCount() == 0);

    // --- thread safety: 4 threads register/resize/unregister concurrently ---
    {
        std::vector<std::thread> threads;
        for (int t = 0; t < 4; ++t)
            threads.emplace_back([&reg, t] {
                for (int i = 0; i < 500; ++i) {
                    TrackedResource r = trackBytes(reg, "t" + std::to_string(t), ResourceCategory::Geometry, 64);
                    r.setBytes(128);
                }
            });
        for (std::thread& th : threads) th.join();
        CHECK(reg.liveCount() == 0 && reg.totalBytes() == 0);
        CHECK(reg.createdCount() == 3 + 2000);
        CHECK(reg.stats(ResourceCategory::Geometry).peakBytes >= 128);
    }
    // the shared registry is a stable singleton
    CHECK(&GpuResourceRegistry::shared() == &GpuResourceRegistry::shared());
}
