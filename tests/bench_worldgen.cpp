// PI-6: world generation benchmark (label "bench", pure CPU, no GL). Generates the preset world
// (worldPresetParams) several times, prints per-stage time (median) and the world hash, and fails
//   - if the hash differs between repetitions (determinism), or
//   - if the hash differs from --expect-hash (x86-64 = ARM64 check), or
//   - if the median total exceeds --max-ms (regression guard; the limit per tier is passed by CI).
// The hash is printed so that CI logs of x86-64 and ARM64 can be compared (the golden hash is also
// asserted in test_worldgen_determinism).
//
//   fuhglgraphics_bench_worldgen [--seed N] [--runs N] [--max-ms MS] [--expect-hash HEX16]

#include <fuhglgraphics/procedural/worldgen.hpp>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace fuhglgraphics::procedural;

int main(int argc, char** argv) {
    unsigned seed = 42;
    int runs = 3;
    double maxMs = 0.0; // 0 = report only
    std::string expectHash; // empty = do not compare
    for (int i = 1; i + 1 < argc; i += 2) {
        if (!std::strcmp(argv[i], "--seed")) seed = static_cast<unsigned>(std::strtoul(argv[i + 1], nullptr, 10));
        else if (!std::strcmp(argv[i], "--runs")) runs = std::max(1, std::atoi(argv[i + 1]));
        else if (!std::strcmp(argv[i], "--max-ms")) maxMs = std::atof(argv[i + 1]);
        else if (!std::strcmp(argv[i], "--expect-hash")) expectHash = argv[i + 1];
        else { std::fprintf(stderr, "unknown option %s\n", argv[i]); return 2; }
    }

    const WorldGenParams params = worldPresetParams(seed);
    std::vector<double> totals;
    std::vector<std::vector<double>> stageMs; // [stage][run]
    std::vector<WorldStage> stageIds;
    std::string hash;
    bool deterministic = true;
    for (int r = 0; r < runs; ++r) {
        WorldGenReport report;
        const GeneratedWorld world = generateWorld(params, &report);
        const std::string h = worldHash(world).hex();
        if (r == 0) {
            hash = h;
            for (const WorldStageRecord& s : report.stages) { stageIds.push_back(s.stage); stageMs.emplace_back(); }
        } else if (h != hash) {
            deterministic = false;
        }
        totals.push_back(report.totalMs);
        for (std::size_t i = 0; i < report.stages.size() && i < stageMs.size(); ++i) stageMs[i].push_back(report.stages[i].ms);
    }
    const auto median = [](std::vector<double> v) {
        std::sort(v.begin(), v.end());
        return v[v.size() / 2];
    };
    std::printf("bench_worldgen: seed=%u runs=%d hash=%s\n", seed, runs, hash.c_str());
    for (std::size_t i = 0; i < stageIds.size(); ++i)
        std::printf("  %-12s %9.1f ms\n", worldStageName(stageIds[i]), median(stageMs[i]));
    const double total = median(totals);
    std::printf("  %-12s %9.1f ms (median of %d)\n", "total", total, runs);

    int rc = 0;
    if (!deterministic) { std::printf("FAIL: world hash differs between repetitions\n"); rc = 1; }
    if (!expectHash.empty() && hash != expectHash) { std::printf("FAIL: hash %s != expected %s\n", hash.c_str(), expectHash.c_str()); rc = 1; }
    if (maxMs > 0.0 && total > maxMs) { std::printf("FAIL: median %.1f ms exceeds limit %.1f ms\n", total, maxMs); rc = 1; }
    return rc;
}
