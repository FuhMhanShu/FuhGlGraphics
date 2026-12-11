#include "fuhglgraphics/scene/scene_query.hpp"

#include "fuhglgraphics/scene/component.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace fuhglgraphics::scene {

namespace {

std::string lowered(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

const char* kindOf(const Component& c) {
    if (c.asMesh()) return "mesh";
    if (c.asWater()) return "water";
    if (c.asTerrain()) return "terrain";
    if (dynamic_cast<const LightComponent*>(&c)) return "light";
    if (dynamic_cast<const CameraComponent*>(&c)) return "camera";
    if (dynamic_cast<const ParticleEmitterComponent*>(&c)) return "particles";
    if (dynamic_cast<const AnimationComponent*>(&c)) return "animation";
    if (dynamic_cast<const LightProbeComponent*>(&c)) return "probe";
    if (dynamic_cast<const DecalComponent*>(&c)) return "decal";
    if (dynamic_cast<const FireComponent*>(&c)) return "fire";
    if (dynamic_cast<const GlassComponent*>(&c)) return "glass";
    if (dynamic_cast<const FlowWaterComponent*>(&c)) return "flowwater";
    if (dynamic_cast<const WeatherComponent*>(&c)) return "weather";
    return "component";
}

} // namespace

std::vector<std::string> componentKinds(const Node& node) {
    std::vector<std::string> out;
    for (const auto& c : node.components()) out.emplace_back(kindOf(*c));
    return out;
}

bool hasComponentKind(const Node& node, const std::string& kind) {
    for (const auto& c : node.components())
        if (kind == kindOf(*c)) return true;
    return false;
}

std::string nodePath(const RuntimeView& view, std::uint32_t record) {
    const auto& recs = view.records();
    if (record >= recs.size()) return {};
    std::vector<const std::string*> names;
    std::uint32_t i = record;
    for (;;) {
        names.push_back(&recs[i].node->name());
        if (recs[i].depth == 0) break;
        i = recs[i].parent;
    }
    std::string path;
    for (auto it = names.rbegin(); it != names.rend(); ++it) {
        if (!path.empty()) path += '/';
        path += **it;
    }
    return path;
}

std::uint32_t subtreeEnd(const RuntimeView& view, std::uint32_t record) {
    const auto& recs = view.records();
    if (record >= recs.size()) return static_cast<std::uint32_t>(recs.size());
    std::uint32_t i = record + 1;
    const std::uint32_t d = recs[record].depth;
    while (i < recs.size() && recs[i].depth > d) ++i;
    return i;
}

bool resolveNode(const RuntimeView& view, const std::string& pathOrName, std::uint32_t& record) {
    const auto& recs = view.records();
    if (recs.empty()) return false;
    if (pathOrName.empty() || pathOrName == "root") {
        record = 0;
        return true;
    }
    if (pathOrName.find('/') == std::string::npos) {
        for (std::uint32_t i = 0; i < recs.size(); ++i)
            if (recs[i].node->name() == pathOrName) {
                record = i;
                return true;
            }
        return false;
    }
    // path: segments walk the children (pre-order: a child's record lies inside its parent's range)
    std::vector<std::string> seg;
    std::size_t start = 0;
    for (;;) {
        const std::size_t slash = pathOrName.find('/', start);
        seg.push_back(pathOrName.substr(start, slash == std::string::npos ? std::string::npos : slash - start));
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    std::size_t k = 0;
    if (!seg.empty() && seg[0] == recs[0].node->name()) k = 1; // optional leading root segment
    std::uint32_t cur = 0;
    for (; k < seg.size(); ++k) {
        const std::uint32_t end = subtreeEnd(view, cur);
        bool found = false;
        for (std::uint32_t i = cur + 1; i < end; ++i) {
            if (recs[i].depth != recs[cur].depth + 1) continue; // direct children only
            if (recs[i].node->name() == seg[k]) {
                cur = i;
                found = true;
                break;
            }
        }
        if (!found) return false;
    }
    record = cur;
    return true;
}

std::vector<SceneHit> findNodes(const RuntimeView& view, const SceneQuery& q, std::size_t* total) {
    std::vector<SceneHit> hits;
    std::size_t count = 0;
    if (total) *total = 0;
    const auto& recs = view.records();
    if (recs.empty()) return hits;
    std::uint32_t first = 0, last = static_cast<std::uint32_t>(recs.size());
    if (!q.under.empty()) {
        std::uint32_t r = 0;
        if (!resolveNode(view, q.under, r)) return hits;
        first = r;
        last = subtreeEnd(view, r);
    }
    const std::string needle = lowered(q.nameContains);
    for (std::uint32_t i = first; i < last; ++i) {
        const RuntimeView::Record& rec = recs[i];
        const int depth = static_cast<int>(rec.depth);
        if (depth < q.minDepth || (q.maxDepth >= 0 && depth > q.maxDepth)) continue;
        const Node& n = *rec.node;
        if (!q.nameEquals.empty() && n.name() != q.nameEquals) continue;
        if (!needle.empty() && lowered(n.name()).find(needle) == std::string::npos) continue;
        if (!q.component.empty() && !hasComponentKind(n, q.component)) continue;
        fuhgl::math::Vec3 mn{}, mx{};
        const bool bounded = n.hasAabb();
        if (bounded) n.worldAabb(mn, mx);
        if (q.useBox) {
            if (!bounded || mx.x < q.boxMin.x || mn.x > q.boxMax.x || mx.y < q.boxMin.y ||
                mn.y > q.boxMax.y || mx.z < q.boxMin.z || mn.z > q.boxMax.z)
                continue;
        }
        float dist = 0.f;
        if (q.useSphere) {
            if (!bounded) continue;
            const auto clampTo = [](float v, float lo, float hi) { return std::max(lo, std::min(hi, v)); };
            const float dx = q.center.x - clampTo(q.center.x, mn.x, mx.x);
            const float dy = q.center.y - clampTo(q.center.y, mn.y, mx.y);
            const float dz = q.center.z - clampTo(q.center.z, mn.z, mx.z);
            if (dx * dx + dy * dy + dz * dz > q.radius * q.radius) continue;
        }
        if (q.sortByDistance) {
            const fuhgl::math::Vec3 c = bounded ? fuhgl::math::Vec3{(mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f, (mn.z + mx.z) * 0.5f}
                                                : fuhgl::math::Vec3{rec.world.m[12], rec.world.m[13], rec.world.m[14]};
            const float dx = c.x - q.from.x, dy = c.y - q.from.y, dz = c.z - q.from.z;
            dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        }
        ++count;
        hits.push_back({i, dist});
    }
    if (q.sortByDistance)
        std::stable_sort(hits.begin(), hits.end(),
                         [](const SceneHit& a, const SceneHit& b) { return a.distance < b.distance; });
    if (q.limit > 0 && hits.size() > q.limit) hits.resize(q.limit);
    if (total) *total = count;
    return hits;
}

} // namespace fuhglgraphics::scene
