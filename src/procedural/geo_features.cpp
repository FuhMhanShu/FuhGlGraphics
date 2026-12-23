#include <fuhglgraphics/procedural/geo_features.hpp>

#include <fuhglgraphics/io/json.hpp>
#include <fuhglgraphics/procedural/citygen.hpp>
#include <fuhglgraphics/procedural/heightmap_import.hpp>
#include <fuhglgraphics/procedural/worldgen.hpp>
#include <fuhglgraphics/water/river.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <utility>

namespace fuhglgraphics::procedural {

using fuhgl::math::Vec2;
using fuhgl::math::Vec3;

namespace {

bool fail(std::string* error, const std::string& reason) {
    if (error) *error = "geo features: " + reason;
    return false;
}

bool readPoints(const io::Json& arr, std::vector<Vec2>& out) {
    out.clear();
    if (!arr.isArray()) return false;
    out.reserve(arr.size());
    for (std::size_t i = 0; i < arr.size(); ++i) {
        const io::Json& pt = arr[i];
        if (!pt.isArray() || pt.size() < 2) return false;
        out.push_back({static_cast<float>(pt[0].asNumber()), static_cast<float>(pt[1].asNumber())});
    }
    return true;
}

bool readLine(const io::Json& j, const char* typeKey, GeoLine& out) {
    if (!j.isObject()) return false;
    out = GeoLine{};
    if (const io::Json* v = j.find(typeKey)) out.type = v->asString();
    if (const io::Json* v = j.find("name")) out.name = v->asString();
    if (const io::Json* v = j.find("footway")) out.footway = v->asString();
    if (const io::Json* v = j.find("surface")) out.surface = v->asString();
    if (const io::Json* v = j.find("width")) out.widthMeters = static_cast<float>(v->asNumber());
    if (const io::Json* v = j.find("bridge")) out.bridge = v->asBool();
    if (const io::Json* v = j.find("tunnel")) out.tunnel = v->asBool();
    if (const io::Json* v = j.find("layer")) out.layer = static_cast<int>(v->asNumber());
    if (const io::Json* v = j.find("lanes")) out.lanes = static_cast<int>(v->asNumber());
    const io::Json* pts = j.find("points");
    return pts && readPoints(*pts, out.points);
}

float smoothstep(float a, float b, float x) {
    const float t = std::min(1.f, std::max(0.f, (x - a) / (b - a)));
    return t * t * (3.f - 2.f * t);
}

float signedArea(const std::vector<Vec2>& poly) {
    float a = 0.f;
    for (std::size_t i = 0, n = poly.size(); i < n; ++i) {
        const Vec2& p = poly[i];
        const Vec2& q = poly[(i + 1) % n];
        a += p.x * q.y - q.x * p.y;
    }
    return 0.5f * a;
}

bool insidePolygon(const std::vector<Vec2>& poly, float x, float y) {
    bool in = false;
    for (std::size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        const Vec2& a = poly[i];
        const Vec2& b = poly[j];
        if ((a.y > y) != (b.y > y) && x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

float distanceToRing(const std::vector<Vec2>& ring, float x, float y) {
    float best = 1e30f;
    for (std::size_t i = 0, n = ring.size(); i < n; ++i) {
        const Vec2& a = ring[i];
        const Vec2& b = ring[(i + 1) % n];
        const float dx = b.x - a.x, dy = b.y - a.y;
        const float len2 = dx * dx + dy * dy;
        const float t = len2 > 0.f ? std::min(1.f, std::max(0.f, ((x - a.x) * dx + (y - a.y) * dy) / len2)) : 0.f;
        const float ex = a.x + dx * t - x, ey = a.y + dy * t - y;
        best = std::min(best, ex * ex + ey * ey);
    }
    return std::sqrt(best);
}

/// @brief Linear resample of a polyline at ~`step` spacing (endpoints kept).
std::vector<Vec2> resample(const std::vector<Vec2>& line, float step) {
    std::vector<Vec2> out;
    if (line.empty()) return out;
    out.push_back(line.front());
    for (std::size_t i = 0; i + 1 < line.size(); ++i) {
        const Vec2 a = line[i], b = line[i + 1];
        const float len = std::hypot(b.x - a.x, b.y - a.y);
        const int n = std::max(1, static_cast<int>(std::ceil(len / std::max(step, 1e-3f))));
        for (int k = 1; k <= n; ++k) {
            const float t = static_cast<float>(k) / static_cast<float>(n);
            out.push_back({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t});
        }
    }
    return out;
}

} // namespace

bool parseGeoFeatures(const std::string& text, GeoFeatures& out, std::string* error) {
    out = GeoFeatures{};
    io::Json root;
    std::string jsonError;
    if (!io::parseJson(text, root, &jsonError)) return fail(error, jsonError);
    if (!root.isObject()) return fail(error, "root is not an object");
    if (const io::Json* f = root.find("format"); f && f->asString() != "fuhgl-geo-features")
        return fail(error, "unknown format '" + f->asString() + "'");
    if (const io::Json* c = root.find("coordinates"); c && c->asString() != "heightmap-pixels")
        return fail(error, "unsupported coordinates '" + c->asString() + "' (heightmap-pixels expected)");
    if (const io::Json* v = root.find("heightmapWidth")) out.heightmapWidth = static_cast<int>(v->asNumber());
    if (const io::Json* v = root.find("heightmapHeight")) out.heightmapHeight = static_cast<int>(v->asNumber());
    if (const io::Json* v = root.find("attribution")) out.attribution = v->asString();
    if (const io::Json* arr = root.find("rivers"); arr && arr->isArray())
        for (std::size_t i = 0; i < arr->size(); ++i) {
            GeoLine l;
            if (!readLine((*arr)[i], "waterway", l)) return fail(error, "bad river " + std::to_string(i));
            out.rivers.push_back(std::move(l));
        }
    if (const io::Json* arr = root.find("roads"); arr && arr->isArray())
        for (std::size_t i = 0; i < arr->size(); ++i) {
            GeoLine l;
            if (!readLine((*arr)[i], "highway", l)) return fail(error, "bad road " + std::to_string(i));
            out.roads.push_back(std::move(l));
        }
    auto readAreas = [&](const char* key, std::vector<GeoArea>& dst) {
        const io::Json* arr = root.find(key);
        if (!arr || !arr->isArray()) return true;
        for (std::size_t i = 0; i < arr->size(); ++i) {
            const io::Json& j = (*arr)[i];
            GeoArea a;
            if (const io::Json* v = j.find("name")) a.name = v->asString();
            if (const io::Json* v = j.find("kind")) a.kind = v->asString();
            const io::Json* rings = j.find("rings");
            if (!rings || !rings->isArray()) return fail(error, std::string("bad ") + key + " " + std::to_string(i));
            for (std::size_t r = 0; r < rings->size(); ++r) {
                std::vector<Vec2> ring;
                if (!readPoints((*rings)[r], ring))
                    return fail(error, std::string("bad ") + key + " ring " + std::to_string(i));
                if (ring.size() >= 3) a.rings.push_back(std::move(ring));
            }
            if (!a.rings.empty()) dst.push_back(std::move(a));
        }
        return true;
    };
    if (!readAreas("lakes", out.lakes) || !readAreas("landuse", out.landuse)) return false;
    if (const io::Json* arr = root.find("buildings"); arr && arr->isArray())
        for (std::size_t i = 0; i < arr->size(); ++i) {
            const io::Json& j = (*arr)[i];
            GeoBuilding b;
            if (const io::Json* v = j.find("building")) b.type = v->asString();
            if (const io::Json* v = j.find("name")) b.name = v->asString();
            if (const io::Json* v = j.find("roofShape")) b.roofShape = v->asString();
            if (const io::Json* v = j.find("levels")) b.levels = static_cast<int>(v->asNumber());
            if (const io::Json* v = j.find("height")) b.heightMeters = static_cast<float>(v->asNumber());
            const io::Json* ring = j.find("ring");
            if (!ring || !readPoints(*ring, b.ring)) return fail(error, "bad building " + std::to_string(i));
            if (b.ring.size() >= 3) out.buildings.push_back(std::move(b));
        }
    return true;
}

bool loadGeoFeatures(const std::string& path, GeoFeatures& out, std::string* error) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return fail(error, "cannot read '" + path + "'");
    const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return parseGeoFeatures(text, out, error);
}

RoadClass roadClassOfHighway(const std::string& h) {
    static const char* highway[] = {"motorway", "trunk", "primary", "secondary", "motorway_link",
                                    "trunk_link", "primary_link", "secondary_link"};
    static const char* country[] = {"tertiary", "tertiary_link", "unclassified", "residential",
                                    "living_street", "service", "track", "road"};
    for (const char* c : highway)
        if (h == c) return RoadClass::Highway;
    for (const char* c : country)
        if (h == c) return RoadClass::Country;
    return RoadClass::Trail;
}

bool skipGeoRoad(const GeoLine& r) {
    if (r.tunnel || r.points.size() < 2) return true;
    if (r.footway == "sidewalk" || r.footway == "crossing" || r.footway == "traffic_island") return true;
    static const char* skip[] = {"steps", "elevator", "platform", "corridor", "proposed", "construction",
                                 "bus_stop", "via_ferrata", "escape", "emergency_bay"};
    for (const char* s : skip)
        if (r.type == s) return true;
    return false;
}

bool geoRoadPaved(const GeoLine& r) {
    if (!r.surface.empty()) {
        static const char* unpaved[] = {"unpaved", "gravel", "fine_gravel", "dirt", "earth", "ground",
                                        "grass", "sand", "mud", "compacted", "pebblestone", "woodchips",
                                        "grass_paver", "rock"};
        for (const char* u : unpaved)
            if (r.surface == u) return false;
        return true;
    }
    return !(r.type == "track" || r.type == "path" || r.type == "bridleway");
}

float geoRoadWidthMeters(const GeoLine& r) {
    float w = r.widthMeters;
    if (w <= 0.f && r.lanes > 0) w = 3.f * static_cast<float>(r.lanes);
    if (w <= 0.f) {
        static const std::pair<const char*, float> defaults[] = {
            {"motorway", 11.f}, {"trunk", 9.f}, {"primary", 7.5f}, {"secondary", 7.f},
            {"tertiary", 6.5f}, {"unclassified", 5.5f}, {"residential", 5.5f}, {"road", 5.f},
            {"living_street", 4.5f}, {"pedestrian", 5.f}, {"service", 3.5f}, {"track", 3.f},
            {"cycleway", 2.5f}, {"footway", 2.f}, {"bridleway", 1.5f}, {"path", 1.3f}};
        w = 4.f;
        for (const auto& d : defaults)
            if (r.type.compare(0, std::string(d.first).size(), d.first) == 0) { w = d.second; break; }
    }
    return std::min(25.f, std::max(1.f, w));
}

float defaultWaterwayWidth(const std::string& w) {
    if (w == "river") return 20.f;
    if (w == "canal") return 10.f;
    if (w == "stream") return 4.f;
    if (w == "brook") return 2.5f;
    return 1.5f; // ditch, drain
}

Vec2 importedPixelToWorld(const ImportedHeightmap& hm, float worldSize, Vec2 px) {
    // inverse of fitImportedTerrain(): the centered square crop of side min(w, h) spans the world
    const int side = std::max(2, std::min(hm.width, hm.height));
    const float x0 = 0.5f * static_cast<float>(hm.width - side);
    const float y0 = 0.5f * static_cast<float>(hm.height - side);
    const float s = (px.x - x0) / static_cast<float>(side - 1);
    const float t = (px.y - y0) / static_cast<float>(side - 1);
    return {(s - 0.5f) * worldSize, (t - 0.5f) * worldSize};
}

std::vector<std::vector<Vec2>> clipPolylineToSquare(const std::vector<Vec2>& line, float half,
                                                    const std::vector<char>* flags,
                                                    std::vector<std::vector<char>>* outFlags) {
    std::vector<std::vector<Vec2>> pieces;
    if (outFlags) outFlags->clear();
    const bool withFlags = flags && flags->size() == line.size();
    auto inside = [&](const Vec2& p) { return std::fabs(p.x) <= half && std::fabs(p.y) <= half; };
    // Liang-Barsky: the parameter range [t0, t1] of segment a->b inside the square
    auto clipSeg = [&](const Vec2& a, const Vec2& b, float& t0, float& t1) {
        t0 = 0.f;
        t1 = 1.f;
        const float d[2] = {b.x - a.x, b.y - a.y};
        const float o[2] = {a.x, a.y};
        for (int k = 0; k < 2; ++k) {
            const float pp[2] = {-d[k], d[k]};
            const float qq[2] = {o[k] + half, half - o[k]};
            for (int e = 0; e < 2; ++e) {
                if (std::fabs(pp[e]) < 1e-12f) {
                    if (qq[e] < 0.f) return false;
                    continue;
                }
                const float r = qq[e] / pp[e];
                if (pp[e] < 0.f) t0 = std::max(t0, r);
                else t1 = std::min(t1, r);
            }
        }
        return t0 <= t1;
    };
    std::vector<Vec2> cur;
    std::vector<char> curFlags;
    auto flush = [&]() {
        if (cur.size() >= 2) {
            pieces.push_back(cur);
            if (outFlags) outFlags->push_back(curFlags);
        }
        cur.clear();
        curFlags.clear();
    };
    for (std::size_t i = 0; i + 1 < line.size(); ++i) {
        const Vec2 a = line[i], b = line[i + 1];
        const char fa = withFlags ? (*flags)[i] : 0, fb = withFlags ? (*flags)[i + 1] : 0;
        float t0 = 0.f, t1 = 1.f;
        if (!clipSeg(a, b, t0, t1)) {
            flush();
            continue;
        }
        const Vec2 pa{a.x + (b.x - a.x) * t0, a.y + (b.y - a.y) * t0};
        const Vec2 pb{a.x + (b.x - a.x) * t1, a.y + (b.y - a.y) * t1};
        if (cur.empty()) {
            cur.push_back(pa);
            curFlags.push_back(inside(a) ? fa : fb);
        }
        cur.push_back(pb);
        curFlags.push_back(inside(b) ? fb : fa);
        if (t1 < 1.f) flush(); // left the square
    }
    flush();
    return pieces;
}

GeoLanduse geoLanduseFromName(const std::string& k) {
    if (k == "forest") return GeoLanduse::Forest;
    if (k == "scrub") return GeoLanduse::Scrub;
    if (k == "meadow") return GeoLanduse::Meadow;
    if (k == "farmland") return GeoLanduse::Farmland;
    if (k == "built") return GeoLanduse::Built;
    if (k == "rock") return GeoLanduse::Rock;
    if (k == "glacier") return GeoLanduse::Glacier;
    if (k == "wetland") return GeoLanduse::Wetland;
    return GeoLanduse::None;
}

int geoBuildingFloors(const GeoBuilding& b) {
    int f = 0;
    if (b.levels > 0) f = b.levels;
    else if (b.heightMeters > 0.f) f = static_cast<int>(std::lround(b.heightMeters / 3.f));
    else {
        const std::string& t = b.type;
        if (t == "apartments" || t == "residential" || t == "hotel" || t == "office") f = 4;
        else if (t == "commercial" || t == "retail" || t == "school" || t == "public" || t == "civic" ||
                 t == "hospital" || t == "university" || t == "church" || t == "townhall")
            f = 3;
        else if (t == "garage" || t == "garages" || t == "shed" || t == "hut" || t == "cabin" || t == "carport" ||
                 t == "industrial" || t == "warehouse" || t == "barn" || t == "farm_auxiliary" || t == "service" ||
                 t == "kiosk" || t == "stable")
            f = 1;
        else f = 2; // house, detached, yes, ...
    }
    return std::min(40, std::max(1, f));
}

void applyGeoLanduse(const GeoFeatures& f, const ImportedHeightmap& hm, GeneratedWorld& w) {
    const int g = w.gridW;
    if (g < 3 || w.gridH != g) return;
    w.landuse.assign(static_cast<std::size_t>(g) * g, 0);
    const float half = 0.5f * w.sizeX;
    const float cell = w.sizeX / static_cast<float>(g - 1);
    // largest areas first: a park inside a residential area keeps its own class
    std::vector<std::vector<Vec2>> worldRings;
    std::vector<GeoLanduse> codes;
    for (const GeoArea& a : f.landuse) {
        const GeoLanduse code = geoLanduseFromName(a.kind);
        if (code == GeoLanduse::None) continue;
        for (const auto& ringPx : a.rings) {
            std::vector<Vec2> ring;
            for (const Vec2& p : ringPx) ring.push_back(importedPixelToWorld(hm, w.sizeX, p));
            worldRings.push_back(std::move(ring));
            codes.push_back(code);
        }
    }
    std::vector<std::size_t> idx(worldRings.size());
    for (std::size_t i = 0; i < idx.size(); ++i) idx[i] = i;
    std::stable_sort(idx.begin(), idx.end(), [&](std::size_t a, std::size_t b) {
        return std::fabs(signedArea(worldRings[a])) > std::fabs(signedArea(worldRings[b]));
    });
    for (std::size_t k : idx) {
        const auto& ring = worldRings[k];
        float minX = 1e30f, minZ = 1e30f, maxX = -1e30f, maxZ = -1e30f;
        for (const Vec2& p : ring) {
            minX = std::min(minX, p.x); maxX = std::max(maxX, p.x);
            minZ = std::min(minZ, p.y); maxZ = std::max(maxZ, p.y);
        }
        const int i0 = std::max(0, static_cast<int>(std::floor((minX + half) / cell)));
        const int i1 = std::min(g - 1, static_cast<int>(std::ceil((maxX + half) / cell)));
        const int j0 = std::max(0, static_cast<int>(std::floor((minZ + half) / cell)));
        const int j1 = std::min(g - 1, static_cast<int>(std::ceil((maxZ + half) / cell)));
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i) {
                const float x = -half + static_cast<float>(i) * cell, z = -half + static_cast<float>(j) * cell;
                if (insidePolygon(ring, x, z))
                    w.landuse[static_cast<std::size_t>(i) + static_cast<std::size_t>(g) * j] =
                        static_cast<unsigned char>(codes[k]);
            }
    }
}

void applyGeoWater(const GeoFeatures& f, const ImportedHeightmap& hm, float unitsPerMeter, GeneratedWorld& w) {
    const int g = w.gridW;
    if (g < 3 || w.gridH != g || w.heightmap.size() != static_cast<std::size_t>(g) * g) return;
    const std::size_t n = static_cast<std::size_t>(g) * g;
    const float m = unitsPerMeter > 0.f ? unitsPerMeter : 1.f; // world units per meter
    const float half = 0.5f * w.sizeX;
    const float cell = w.sizeX / static_cast<float>(g - 1);
    const float hs = std::max(1e-6f, w.heightScale);
    w.waterMask.assign(n, 0);
    if (w.flowmap.size() != n) w.flowmap.assign(n, 0.f);
    if (w.pondMask.size() != n) w.pondMask.assign(n, 0);
    std::vector<unsigned char> lakeMask(n, 0);
    auto cellPos = [&](int i, int j) {
        return Vec2{-half + static_cast<float>(i) * cell, -half + static_cast<float>(j) * cell};
    };
    auto toWorld = [&](const std::vector<Vec2>& px) {
        std::vector<Vec2> out;
        out.reserve(px.size());
        for (const Vec2& p : px) out.push_back(importedPixelToWorld(hm, w.sizeX, p));
        return out;
    };

    // --- lakes: flat surface at the measured shore level, carved basin, surface mesh ---
    for (const GeoArea& lake : f.lakes) {
        for (const auto& ringPx : lake.rings) {
            std::vector<Vec2> ring = toWorld(ringPx);
            if (ring.size() >= 2 && std::hypot(ring.front().x - ring.back().x, ring.front().y - ring.back().y) < 1e-4f)
                ring.pop_back(); // closed ring -> open polygon
            if (ring.size() < 3) continue;
            if (signedArea(ring) < 0.f) std::reverse(ring.begin(), ring.end());
            float minX = 1e30f, minZ = 1e30f, maxX = -1e30f, maxZ = -1e30f;
            for (const Vec2& p : ring) {
                minX = std::min(minX, p.x); maxX = std::max(maxX, p.x);
                minZ = std::min(minZ, p.y); maxZ = std::max(maxZ, p.y);
            }
            const int i0 = std::max(0, static_cast<int>(std::floor((minX + half) / cell)));
            const int i1 = std::min(g - 1, static_cast<int>(std::ceil((maxX + half) / cell)));
            const int j0 = std::max(0, static_cast<int>(std::floor((minZ + half) / cell)));
            const int j1 = std::min(g - 1, static_cast<int>(std::ceil((maxZ + half) / cell)));
            std::vector<std::size_t> cells;
            std::vector<float> heights;
            for (int j = j0; j <= j1; ++j)
                for (int i = i0; i <= i1; ++i) {
                    const Vec2 c = cellPos(i, j);
                    if (!insidePolygon(ring, c.x, c.y)) continue;
                    const std::size_t idx = static_cast<std::size_t>(i) + static_cast<std::size_t>(g) * j;
                    cells.push_back(idx);
                    heights.push_back(w.heightmap[idx] * hs);
                }
            if (cells.size() < 3) continue; // smaller than the grid resolves
            // the DEM shows the water surface: a low percentile is robust against shore samples
            std::vector<float> sorted = heights;
            const std::size_t k = sorted.size() / 4;
            std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(k), sorted.end());
            const float level = sorted[k];
            const float maxDepth = 8.f * m;
            for (std::size_t c = 0; c < cells.size(); ++c) {
                const std::size_t idx = cells[c];
                const Vec2 p = cellPos(static_cast<int>(idx % g), static_cast<int>(idx / g));
                const float d = distanceToRing(ring, p.x, p.y);
                const float bed = level - 0.3f * m - std::min(maxDepth, 0.2f * d);
                w.heightmap[idx] = std::min(w.heightmap[idx], bed / hs);
                lakeMask[idx] = 1;
                w.waterMask[idx] = 1;
                w.pondMask[idx] = 1;
                w.flowmap[idx] = 1.f;
            }
            // surface mesh: the shoreline clipped to the world square, ear-clipped
            std::vector<Vec2> poly = ring;
            const Vec2 corners[4] = {{-half, -half}, {half, -half}, {half, half}, {-half, half}};
            for (int e = 0; e < 4 && poly.size() >= 3; ++e) poly = clipHalfPlane(poly, corners[e], corners[(e + 1) % 4]);
            if (poly.size() < 3) continue;
            GeoLakeSurface surf;
            surf.name = lake.name;
            surf.level = level;
            surf.ring = poly;
            const std::vector<std::uint32_t> tris = earClip(poly);
            for (const Vec2& p : poly) {
                const float depth = std::max(0.f, level - w.heightAt(p.x, p.y));
                surf.surface.vertices.insert(surf.surface.vertices.end(),
                                             {p.x, level, p.y, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 0.f, depth});
            }
            surf.surface.indices.assign(tris.begin(), tris.end());
            // earClip works in (x, y) = (x, z); with z pointing south the winding flips -> keep
            // the triangles facing up (+y)
            for (std::size_t t = 0; t + 2 < surf.surface.indices.size(); t += 3)
                std::swap(surf.surface.indices[t + 1], surf.surface.indices[t + 2]);
            if (!surf.surface.indices.empty()) w.geoLakes.push_back(std::move(surf));
        }
    }

    // --- rivers: OSM course (flow direction), monotone surface, hydraulics, ribbon ---
    const float bankDrop = 0.45f * m;
    const float minSlope = 0.0015f;
    const float step = std::max(0.5f * cell, 1.f * m);
    for (const GeoLine& rv : f.rivers) {
        if (rv.tunnel || rv.points.size() < 2) continue;
        const float widthM = rv.widthMeters > 0.f ? rv.widthMeters : defaultWaterwayWidth(rv.type);
        const float width = std::max(widthM * m, 1.2f * cell); // narrower than a cell is not carved
        const float depthM = std::min(3.f, std::max(0.3f, 0.12f * widthM));
        for (const auto& piece : clipPolylineToSquare(toWorld(rv.points), half - cell)) {
            const std::vector<Vec2> pts = resample(piece, step);
            if (pts.size() < 2) continue;
            // Room below the bridges: the measured ground is hardly higher than the water, so a deck
            // would lie on it. The river sinks towards a bridge with a gentle slope.
            constexpr float kBridgeRoom = 0.9f, kApproachSlope = 0.02f;
            std::vector<float> ceiling(pts.size(), 1e30f);
            for (const GeoLine& road : f.roads) {
                if (!road.bridge || skipGeoRoad(road) || road.points.size() < 2) continue;
                const std::vector<Vec2> line = toWorld(road.points);
                const auto inside = [&](const Vec2& q) { return std::fabs(q.x) <= half && std::fabs(q.y) <= half; };
                if (!inside(line.front()) || !inside(line.back())) continue;
                const float deck = std::min(w.heightAt(line.front().x, line.front().y), w.heightAt(line.back().x, line.back().y));
                const float near = 0.5f * std::max(1.f, geoRoadWidthMeters(road) * m) + step;
                for (std::size_t i = 0; i < pts.size(); ++i)
                    for (std::size_t k = 0; k + 1 < line.size(); ++k) {
                        const Vec2 a = line[k], b = line[k + 1];
                        const float dx = b.x - a.x, dz = b.y - a.y;
                        const float t = std::min(1.f, std::max(0.f, ((pts[i].x - a.x) * dx + (pts[i].y - a.y) * dz) /
                                                                        std::max(1e-6f, dx * dx + dz * dz)));
                        if (std::hypot(pts[i].x - a.x - dx * t, pts[i].y - a.y - dz * t) <= near)
                            ceiling[i] = std::min(ceiling[i], deck - kBridgeRoom * m);
                    }
            }
            for (std::size_t i = pts.size() - 1; i-- > 0;)
                ceiling[i] = std::min(ceiling[i], ceiling[i + 1] + kApproachSlope * std::hypot(pts[i + 1].x - pts[i].x, pts[i + 1].y - pts[i].y));
            water::River river;
            float surface = 0.f, dist = 0.f;
            for (std::size_t i = 0; i < pts.size(); ++i) {
                const Vec2 p = pts[i];
                const int ci = std::min(g - 1, std::max(0, static_cast<int>((p.x + half) / cell + 0.5f)));
                const int cj = std::min(g - 1, std::max(0, static_cast<int>((p.y + half) / cell + 0.5f)));
                if (lakeMask[static_cast<std::size_t>(ci) + static_cast<std::size_t>(g) * cj] && i > 0)
                    break; // the river ends in a lake
                const float terrain = w.heightAt(p.x, p.y);
                if (i > 0) dist += std::hypot(p.x - pts[i - 1].x, p.y - pts[i - 1].y);
                const float target = std::min(terrain - bankDrop, ceiling[i]);
                surface = i == 0 ? target
                                 : std::min(surface - minSlope * std::hypot(p.x - pts[i - 1].x, p.y - pts[i - 1].y), target);
                water::RiverPoint rp;
                rp.pos = {p.x, surface, p.y};
                const Vec2 nb = pts[std::min(i + 1, pts.size() - 1)], pb = pts[i > 0 ? i - 1 : 0];
                const float dl = std::hypot(nb.x - pb.x, nb.y - pb.y);
                rp.dir = dl > 1e-6f ? Vec2{(nb.x - pb.x) / dl, (nb.y - pb.y) / dl} : Vec2{0.f, 1.f};
                rp.distance = dist;
                rp.terrain = terrain;
                rp.width = width;
                rp.depth = depthM * m;
                river.path.push_back(rp);
            }
            if (river.path.size() < 2) continue;
            for (std::size_t i = 0; i < river.path.size(); ++i) {
                water::RiverPoint& rp = river.path[i];
                // surface slope toward the next sample (the last one looks back)
                const std::size_t b = i + 1 < river.path.size() ? i + 1 : i;
                const std::size_t a = b == i ? i - 1 : i;
                const float ds = std::max(1e-4f, river.path[b].distance - river.path[a].distance);
                rp.slope = std::max(0.f, (river.path[a].pos.y - river.path[b].pos.y) / ds);
                rp.speed = water::manningSpeed(depthM, rp.slope, 0.035f, 0.35f, 6.f) * m;
                rp.discharge = widthM * depthM * rp.speed / m;
                rp.foam = smoothstep(0.05f, 0.13f, rp.slope);
            }
            river.length = river.path.back().distance;
            river.drop = river.path.front().pos.y - river.path.back().pos.y;
            river.mouth = river.path.back().pos;
            water::RiverParams rparams;
            rparams.crossSegments = 8;
            water::buildRiverMeshes(river, rparams);
            w.geoRivers.push_back(std::move(river));
        }
    }
    if (!w.geoRivers.empty()) {
        std::vector<const water::River*> ptrs;
        for (const auto& r : w.geoRivers) ptrs.push_back(&r);
        const water::RiverCarver carver(ptrs, std::max(4.f, 2.f * cell));
        // A road beside the river or up to a bridge keeps its height, like on a quay wall: the
        // sloped bank would pull it down and leave the bridge head in a ditch.
        constexpr float kQuayBlend = 2.f;
        std::vector<float> quay(n, 0.f); // 1 = keep the ground, 0 = carve
        for (const GeoLine& road : f.roads) {
            if (road.bridge || skipGeoRoad(road)) continue;
            const float keep = 0.5f * std::max(1.f, geoRoadWidthMeters(road) * m) + 0.5f * m + 0.5f * cell;
            const float reach = keep + kQuayBlend * m;
            const std::vector<Vec2> line = toWorld(road.points);
            for (std::size_t k = 0; k + 1 < line.size(); ++k) {
                const Vec2 a = line[k], b = line[k + 1];
                const float dx = b.x - a.x, dz = b.y - a.y, len2 = std::max(1e-6f, dx * dx + dz * dz);
                const auto toCell = [&](float v) { return static_cast<int>(std::floor(std::min(half, std::max(-half, v)) / cell + half / cell)); };
                const int i0 = std::max(0, toCell(std::min(a.x, b.x) - reach)), i1 = std::min(g - 1, toCell(std::max(a.x, b.x) + reach) + 1);
                const int j0 = std::max(0, toCell(std::min(a.y, b.y) - reach)), j1 = std::min(g - 1, toCell(std::max(a.y, b.y) + reach) + 1);
                for (int j = j0; j <= j1; ++j)
                    for (int i = i0; i <= i1; ++i) {
                        const Vec2 c = cellPos(i, j);
                        const float t = std::min(1.f, std::max(0.f, ((c.x - a.x) * dx + (c.y - a.y) * dz) / len2));
                        const float d = std::hypot(c.x - a.x - dx * t, c.y - a.y - dz * t);
                        float& q = quay[static_cast<std::size_t>(i) + static_cast<std::size_t>(g) * j];
                        q = std::max(q, 1.f - smoothstep(keep, reach, d));
                    }
            }
        }
        for (int j = 0; j < g; ++j)
            for (int i = 0; i < g; ++i) {
                const std::size_t idx = static_cast<std::size_t>(i) + static_cast<std::size_t>(g) * j;
                if (lakeMask[idx]) continue; // the basin stays (no levee at a river mouth)
                const Vec2 c = cellPos(i, j);
                const float h = w.heightmap[idx] * hs;
                const float carved = carver.carve(c.x, c.y, h);
                float surf = 0.f;
                const bool wet = carver.waterAt(c.x, c.y, &surf);
                w.heightmap[idx] = (wet ? carved : carved + (h - carved) * quay[idx]) / hs;
                if (wet) {
                    w.waterMask[idx] = 1;
                    w.flowmap[idx] = 1.f;
                }
            }
    }
}

std::vector<FixedRoad> geoFixedRoads(const GeoFeatures& f, const ImportedHeightmap& hm, float worldSize) {
    std::vector<FixedRoad> roads;
    const float half = 0.5f * worldSize;
    const int side = std::max(2, std::min(hm.width, hm.height));
    const float upm = hm.metersPerPixel > 0.f
                          ? worldSize / (hm.metersPerPixel * static_cast<float>(side - 1))
                          : 1.f;
    for (const GeoLine& r : f.roads) {
        if (skipGeoRoad(r)) continue;
        std::vector<Vec2> world;
        world.reserve(r.points.size());
        for (const Vec2& p : r.points) world.push_back(importedPixelToWorld(hm, worldSize, p));
        const std::vector<char> flags(world.size(), r.bridge ? 1 : 0);
        std::vector<std::vector<char>> pieceFlags;
        // keep a small margin: the road generator does not carve the outermost grid ring
        const auto pieces = clipPolylineToSquare(world, half * 0.995f, &flags, &pieceFlags);
        for (std::size_t k = 0; k < pieces.size(); ++k) {
            FixedRoad fr;
            fr.cls = roadClassOfHighway(r.type);
            fr.points = pieces[k];
            fr.bridge = pieceFlags[k];
            fr.paved = geoRoadPaved(r);
            fr.width = std::max(1.f, geoRoadWidthMeters(r) * upm); // stays visible in scaled-down worlds
            roads.push_back(std::move(fr));
        }
    }
    return roads;
}

} // namespace fuhglgraphics::procedural
