#include <fuhglgraphics/procedural/heightmap_import.hpp>

#include <fuhglgraphics/io/json.hpp>
#include <fuhglgraphics/io/png.hpp>
#include <fuhglgraphics/procedural/worldgen.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>

namespace fuhglgraphics::procedural {

namespace {

bool fail(std::string* error, const std::string& reason) {
    if (error) *error = "heightmap: " + reason;
    return false;
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string extensionOf(const std::string& path) {
    const std::size_t slash = path.find_last_of("/\\");
    const std::size_t dot = path.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return {};
    return lower(path.substr(dot + 1));
}

std::string withoutExtension(const std::string& path) {
    const std::size_t slash = path.find_last_of("/\\");
    const std::size_t dot = path.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return path;
    return path.substr(0, dot);
}

bool readBytes(const std::string& path, std::vector<unsigned char>& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

/// @brief Replaces no-data samples by the lowest valid one and sets min/max.
bool finalize(ImportedHeightmap& out, float noDataBelow, std::string* error) {
    float lo = 0.f, hi = 0.f;
    bool any = false;
    for (float m : out.meters) {
        if (!std::isfinite(m) || m < noDataBelow) continue;
        lo = any ? std::min(lo, m) : m;
        hi = any ? std::max(hi, m) : m;
        any = true;
    }
    if (!any) return fail(error, "no valid samples (all below no-data threshold)");
    for (float& m : out.meters)
        if (!std::isfinite(m) || m < noDataBelow) m = lo;
    out.minMeters = lo;
    out.maxMeters = hi;
    return true;
}

} // namespace

bool heightEncodingFromName(const std::string& name, HeightEncoding& out) {
    const std::string n = lower(name);
    if (n == "auto") out = HeightEncoding::Auto;
    else if (n == "gray16") out = HeightEncoding::Gray16;
    else if (n == "gray8") out = HeightEncoding::Gray8;
    else if (n == "terrarium") out = HeightEncoding::Terrarium;
    else if (n == "terrainrgb" || n == "terrain-rgb") out = HeightEncoding::TerrainRgb;
    else if (n == "raw32" || n == "rawfloat32" || n == "float32") out = HeightEncoding::RawFloat32;
    else return false;
    return true;
}

const char* heightEncodingName(HeightEncoding e) {
    switch (e) {
    case HeightEncoding::Auto: return "auto";
    case HeightEncoding::Gray16: return "gray16";
    case HeightEncoding::Gray8: return "gray8";
    case HeightEncoding::Terrarium: return "terrarium";
    case HeightEncoding::TerrainRgb: return "terrainrgb";
    case HeightEncoding::RawFloat32: return "raw32";
    }
    return "auto";
}

float ImportedHeightmap::sample(float u, float v) const {
    if (!valid()) return 0.f;
    const float fx = std::min(1.f, std::max(0.f, u)) * static_cast<float>(width - 1);
    const float fy = std::min(1.f, std::max(0.f, v)) * static_cast<float>(height - 1);
    const int x0 = std::min(width - 2, static_cast<int>(fx));
    const int y0 = std::min(height - 2, static_cast<int>(fy));
    const float tx = fx - static_cast<float>(x0), ty = fy - static_cast<float>(y0);
    auto at = [&](int x, int y) {
        return meters[static_cast<std::size_t>(x) + static_cast<std::size_t>(width) * static_cast<std::size_t>(y)];
    };
    const float top = at(x0, y0) * (1.f - tx) + at(x0 + 1, y0) * tx;
    const float bottom = at(x0, y0 + 1) * (1.f - tx) + at(x0 + 1, y0 + 1) * tx;
    return top * (1.f - ty) + bottom * ty;
}

bool decodeHeightmap(const unsigned char* bytes, std::size_t size, const HeightmapImportOptions& options,
                     ImportedHeightmap& out, std::string* error) {
    out = ImportedHeightmap{};
    out.metersPerPixel = std::max(0.f, options.metersPerPixel);
    if (!bytes || size == 0) return fail(error, "empty input");

    if (options.encoding == HeightEncoding::RawFloat32) {
        const int w = options.rawWidth, h = options.rawHeight;
        if (w < 2 || h < 2) return fail(error, "raw32 needs rawWidth/rawHeight >= 2");
        const std::size_t count = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
        if (size != count * 4u)
            return fail(error, "raw32 size " + std::to_string(size) + " bytes != " + std::to_string(w) + "x" +
                                   std::to_string(h) + "x4");
        out.width = w;
        out.height = h;
        out.meters.resize(count);
        for (std::size_t i = 0; i < count; ++i) { // little-endian, independent of the host
            const unsigned char* b = bytes + i * 4u;
            const std::uint32_t bits = static_cast<std::uint32_t>(b[0]) | (static_cast<std::uint32_t>(b[1]) << 8) |
                                       (static_cast<std::uint32_t>(b[2]) << 16) |
                                       (static_cast<std::uint32_t>(b[3]) << 24);
            float m = 0.f;
            std::memcpy(&m, &bits, sizeof m);
            out.meters[i] = m;
        }
        return finalize(out, options.noDataBelowMeters, error);
    }

    io::PngDecoder png;
    if (!png.decode(bytes, size)) return fail(error, png.error());
    const io::ImageData& img = png.image();
    out.width = img.width;
    out.height = img.height;
    if (out.width < 2 || out.height < 2) return fail(error, "image smaller than 2x2");
    const std::size_t count = static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height);
    out.meters.resize(count);

    HeightEncoding enc = options.encoding;
    if (enc == HeightEncoding::Auto) {
        // gray PNG: R == G == B everywhere; 16-bit gray keeps its full samples
        bool gray = true;
        for (std::size_t i = 0; i < count && gray; ++i)
            gray = img.rgba[i * 4] == img.rgba[i * 4 + 1] && img.rgba[i * 4] == img.rgba[i * 4 + 2];
        enc = !png.gray16().empty() ? HeightEncoding::Gray16 : gray ? HeightEncoding::Gray8 : HeightEncoding::Terrarium;
    }
    if (enc == HeightEncoding::Gray16 || enc == HeightEncoding::Gray8) {
        const bool full16 = enc == HeightEncoding::Gray16 && !png.gray16().empty();
        const float maxSample = full16 ? 65535.f : 255.f;
        const bool ranged = options.maxMeters != options.minMeters;
        const float scale = ranged ? (options.maxMeters - options.minMeters) / maxSample : 1.f;
        for (std::size_t i = 0; i < count; ++i) {
            const float s = full16 ? static_cast<float>(png.gray16()[i]) : static_cast<float>(img.rgba[i * 4]);
            out.meters[i] = options.minMeters + s * scale;
        }
    } else if (enc == HeightEncoding::Terrarium) {
        for (std::size_t i = 0; i < count; ++i) {
            const unsigned char* p = &img.rgba[i * 4];
            out.meters[i] = static_cast<float>(p[0]) * 256.f + static_cast<float>(p[1]) +
                            static_cast<float>(p[2]) / 256.f - 32768.f;
        }
    } else if (enc == HeightEncoding::TerrainRgb) {
        for (std::size_t i = 0; i < count; ++i) {
            const unsigned char* p = &img.rgba[i * 4];
            const double v = static_cast<double>(p[0]) * 65536.0 + static_cast<double>(p[1]) * 256.0 +
                             static_cast<double>(p[2]);
            out.meters[i] = static_cast<float>(-10000.0 + v * 0.1);
        }
    } else {
        return fail(error, "raw32 encoding needs raw bytes, got a PNG");
    }
    return finalize(out, options.noDataBelowMeters, error);
}

bool loadHeightmapFile(const std::string& path, HeightmapImportOptions options, ImportedHeightmap& out,
                       std::string* error) {
    std::string attribution;
    std::vector<unsigned char> sidecarBytes;
    if (readBytes(withoutExtension(path) + ".json", sidecarBytes) && !sidecarBytes.empty()) {
        io::Json meta;
        std::string jsonError;
        if (!io::parseJson(std::string(sidecarBytes.begin(), sidecarBytes.end()), meta, &jsonError))
            return fail(error, "sidecar json: " + jsonError);
        if (options.encoding == HeightEncoding::Auto) {
            if (const io::Json* e = meta.find("encoding")) {
                if (!heightEncodingFromName(e->asString(), options.encoding))
                    return fail(error, "sidecar json: unknown encoding '" + e->asString() + "'");
            }
        }
        if (options.minMeters == options.maxMeters) {
            if (const io::Json* v = meta.find("minMeters")) options.minMeters = static_cast<float>(v->asNumber());
            if (const io::Json* v = meta.find("maxMeters")) options.maxMeters = static_cast<float>(v->asNumber());
        }
        if (options.metersPerPixel <= 0.f)
            if (const io::Json* v = meta.find("metersPerPixel")) options.metersPerPixel = static_cast<float>(v->asNumber());
        if (options.rawWidth <= 0)
            if (const io::Json* v = meta.find("width")) options.rawWidth = static_cast<int>(v->asNumber());
        if (options.rawHeight <= 0)
            if (const io::Json* v = meta.find("height")) options.rawHeight = static_cast<int>(v->asNumber());
        if (const io::Json* v = meta.find("attribution")) attribution = v->asString();
    }
    if (options.encoding == HeightEncoding::Auto) {
        const std::string ext = extensionOf(path);
        if (ext == "r32" || ext == "f32" || ext == "raw" || ext == "bin") options.encoding = HeightEncoding::RawFloat32;
    }
    std::vector<unsigned char> bytes;
    if (!readBytes(path, bytes)) return fail(error, "cannot read '" + path + "'");
    if (!decodeHeightmap(bytes.data(), bytes.size(), options, out, error)) return false;
    out.attribution = attribution;
    return true;
}

ImportedTerrainFit fitImportedTerrain(const ImportedHeightmap& hm, int grid, float worldSize,
                                      float verticalExaggeration, float waterMeters, float fallbackHeight) {
    ImportedTerrainFit fit;
    fit.grid = std::max(2, grid);
    const std::size_t n = static_cast<std::size_t>(fit.grid) * static_cast<std::size_t>(fit.grid);
    fit.normalized.assign(n, 0.f);
    if (!hm.valid()) return fit;

    // center crop to a square in sample space (the pipeline grid is square)
    const int side = std::min(hm.width, hm.height);
    const float u0 = 0.5f * static_cast<float>(hm.width - side) / static_cast<float>(hm.width - 1);
    const float v0 = 0.5f * static_cast<float>(hm.height - side) / static_cast<float>(hm.height - 1);
    const float du = static_cast<float>(side - 1) / static_cast<float>(hm.width - 1);
    const float dv = static_cast<float>(side - 1) / static_cast<float>(hm.height - 1);

    std::vector<float> meters(n);
    float lo = 0.f, hi = 0.f;
    for (int j = 0; j < fit.grid; ++j)
        for (int i = 0; i < fit.grid; ++i) {
            const float s = static_cast<float>(i) / static_cast<float>(fit.grid - 1);
            const float t = static_cast<float>(j) / static_cast<float>(fit.grid - 1);
            const float m = hm.sample(u0 + s * du, v0 + t * dv);
            meters[static_cast<std::size_t>(i) + static_cast<std::size_t>(fit.grid) * static_cast<std::size_t>(j)] = m;
            lo = (i == 0 && j == 0) ? m : std::min(lo, m);
            hi = (i == 0 && j == 0) ? m : std::max(hi, m);
        }
    const float range = std::max(1e-3f, hi - lo);
    for (std::size_t k = 0; k < n; ++k) fit.normalized[k] = (meters[k] - lo) / range;
    fit.minMeters = lo;
    fit.maxMeters = hi;

    const float extentMeters = hm.metersPerPixel * static_cast<float>(side - 1);
    if (extentMeters > 0.f && worldSize > 0.f) {
        fit.unitsPerMeter = worldSize / extentMeters;
        fit.heightScale = range * fit.unitsPerMeter * std::max(0.01f, verticalExaggeration);
    } else {
        fit.heightScale = fallbackHeight * std::max(0.01f, verticalExaggeration);
    }
    fit.heightScale = std::max(1e-3f, fit.heightScale);
    if (waterMeters > lo) fit.waterLevel = std::min(1.f, (waterMeters - lo) / range);
    return fit;
}

WorldGenParams importedTerrainParams(std::shared_ptr<const ImportedHeightmap> heightmap, unsigned seed) {
    WorldGenParams p;
    p.mode = WorldGenParams::Mode::Landscape;
    p.seed = seed;
    p.importedTerrain = std::move(heightmap);
    p.erosionDroplets = 0; // keep the measured relief
    p.thermalPasses = 0;
    p.terraceSteps = 0;
    p.riverCount = 0;      // real rivers come from vector data (OSM), not from carving
    p.lakeRadius = 0.f;
    p.waterLevel = 0.f;    // derived from importedWaterMeters
    return p;
}

} // namespace fuhglgraphics::procedural
