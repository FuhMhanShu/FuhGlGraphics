#include "fuhglgraphics/gpu/gpu_resources.hpp"

#include "fuhglgraphics/render/render_graph_info.hpp" // bytesPerTexel / formatName

#include <fuhgl/gl/debug.hpp>
#include <fuhgl/gl/renderbuffer.hpp>
#include <fuhgl/gl/texture.hpp>

#include <algorithm>
#include <cstdio>

namespace fuhglgraphics::gpu {

const char* categoryName(ResourceCategory c) {
    switch (c) {
    case ResourceCategory::GBuffer: return "gbuffer";
    case ResourceCategory::PostGraph: return "postgraph";
    case ResourceCategory::Shadow: return "shadow";
    case ResourceCategory::Reflection: return "reflection";
    case ResourceCategory::Output: return "output";
    case ResourceCategory::Probe: return "probe";
    case ResourceCategory::Particle: return "particle";
    case ResourceCategory::Skinning: return "skinning";
    case ResourceCategory::Geometry: return "geometry";
    case ResourceCategory::Texture: return "texture";
    case ResourceCategory::Ui: return "ui";
    case ResourceCategory::Internal: return "internal";
    case ResourceCategory::Other: return "other";
    }
    return "?";
}

const char* kindName(ResourceKind k) {
    switch (k) {
    case ResourceKind::Texture: return "texture";
    case ResourceKind::Renderbuffer: return "renderbuffer";
    case ResourceKind::Buffer: return "buffer";
    case ResourceKind::Aggregate: return "aggregate";
    }
    return "?";
}

std::size_t textureBytes(std::uint32_t internalFormat, int width, int height, int depth, int levels, int samples) {
    const std::size_t bpp = render::bytesPerTexel(internalFormat);
    const std::size_t s = samples > 1 ? static_cast<std::size_t>(samples) : 1u;
    std::size_t total = 0;
    int w = std::max(width, 0), h = std::max(height, 0);
    for (int l = 0; l < std::max(levels, 1); ++l) {
        total += static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * static_cast<std::size_t>(std::max(depth, 1));
        w = std::max(w / 2, 1);
        h = std::max(h / 2, 1);
    }
    return total * bpp * s;
}

// --- registry ---------------------------------------------------------------------------

GpuResourceRegistry& GpuResourceRegistry::shared() {
    static GpuResourceRegistry* r = new GpuResourceRegistry(); // intentionally leaked: outlives statics
    return *r;
}

void GpuResourceRegistry::addBytes(ResourceCategory c, std::size_t bytes) {
    CategoryStats& st = stats_[static_cast<std::size_t>(c)];
    st.bytes += bytes;
    st.peakBytes = std::max(st.peakBytes, st.bytes);
    total_ += bytes;
    peak_ = std::max(peak_, total_);
}

void GpuResourceRegistry::subBytes(ResourceCategory c, std::size_t bytes) {
    CategoryStats& st = stats_[static_cast<std::size_t>(c)];
    st.bytes -= std::min(st.bytes, bytes);
    total_ -= std::min(total_, bytes);
}

std::uint32_t GpuResourceRegistry::add(ResourceRecord record) {
    std::lock_guard<std::mutex> lock(mutex_);
    record.id = nextId_++;
    if (nextId_ == 0) nextId_ = 1;
    record.serial = ++serial_;
    addBytes(record.category, record.bytes);
    ++stats_[static_cast<std::size_t>(record.category)].count;
    live_.push_back(std::move(record));
    return live_.back().id;
}

void GpuResourceRegistry::update(std::uint32_t id, std::size_t bytes) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (ResourceRecord& r : live_)
        if (r.id == id) {
            if (r.bytes == bytes) return;
            subBytes(r.category, r.bytes);
            addBytes(r.category, bytes);
            r.bytes = bytes;
            return;
        }
}

void GpuResourceRegistry::remove(std::uint32_t id) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (std::size_t i = 0; i < live_.size(); ++i)
        if (live_[i].id == id) {
            subBytes(live_[i].category, live_[i].bytes);
            CategoryStats& st = stats_[static_cast<std::size_t>(live_[i].category)];
            if (st.count) --st.count;
            live_.erase(live_.begin() + static_cast<std::ptrdiff_t>(i)); // keeps creation order
            return;
        }
}

std::vector<ResourceRecord> GpuResourceRegistry::snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return live_;
}

bool GpuResourceRegistry::find(std::uint32_t id, ResourceRecord& out) const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const ResourceRecord& r : live_)
        if (r.id == id) { out = r; return true; }
    return false;
}

CategoryStats GpuResourceRegistry::stats(ResourceCategory c) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return stats_[static_cast<std::size_t>(c)];
}

std::size_t GpuResourceRegistry::totalBytes() const { std::lock_guard<std::mutex> l(mutex_); return total_; }
std::size_t GpuResourceRegistry::peakBytes() const { std::lock_guard<std::mutex> l(mutex_); return peak_; }
std::uint32_t GpuResourceRegistry::liveCount() const {
    std::lock_guard<std::mutex> l(mutex_);
    return static_cast<std::uint32_t>(live_.size());
}
std::uint64_t GpuResourceRegistry::createdCount() const { std::lock_guard<std::mutex> l(mutex_); return serial_; }

void GpuResourceRegistry::resetPeaks() {
    std::lock_guard<std::mutex> l(mutex_);
    peak_ = total_;
    for (CategoryStats& s : stats_) s.peakBytes = s.bytes;
}

// --- tracking helpers -----------------------------------------------------------------

TrackedResource trackTexture(GpuResourceRegistry& registry, const fuhgl::Texture& texture, std::string name,
                             ResourceCategory category, std::uint32_t internalFormat, int width, int height,
                             int depth, int levels, int samples, Lifetime lifetime) {
    if (texture.id()) fuhgl::gl::objectLabel(fuhgl::gl::ObjectType::Texture, texture.id(), name.c_str());
    ResourceRecord r;
    r.name = std::move(name);
    r.category = category;
    r.kind = ResourceKind::Texture;
    r.lifetime = lifetime;
    r.glName = texture.id();
    r.width = width;
    r.height = height;
    r.depth = depth;
    r.format = internalFormat;
    r.samples = samples;
    r.bytes = textureBytes(internalFormat, width, height, depth, levels, samples);
    return TrackedResource(registry, std::move(r));
}

TrackedResource trackRenderbuffer(GpuResourceRegistry& registry, const fuhgl::Renderbuffer& rb, std::string name,
                                  ResourceCategory category, std::uint32_t internalFormat, int width, int height,
                                  int samples) {
    if (rb.id()) fuhgl::gl::objectLabel(fuhgl::gl::ObjectType::Renderbuffer, rb.id(), name.c_str());
    ResourceRecord r;
    r.name = std::move(name);
    r.category = category;
    r.kind = ResourceKind::Renderbuffer;
    r.glName = rb.id();
    r.width = width;
    r.height = height;
    r.format = internalFormat;
    r.samples = samples;
    r.bytes = textureBytes(internalFormat, width, height, 1, 1, samples);
    return TrackedResource(registry, std::move(r));
}

TrackedResource trackBytes(GpuResourceRegistry& registry, std::string name, ResourceCategory category,
                           std::size_t bytes, ResourceKind kind, Lifetime lifetime, std::uint32_t glName) {
    ResourceRecord r;
    r.name = std::move(name);
    r.category = category;
    r.kind = kind;
    r.lifetime = lifetime;
    r.glName = glName;
    r.bytes = bytes;
    return TrackedResource(registry, std::move(r));
}

// --- reports --------------------------------------------------------------------------

std::string formatGpuMemory(const GpuResourceRegistry& registry, int top) {
    const std::vector<ResourceRecord> live = registry.snapshot();
    std::string o;
    char line[256];
    std::snprintf(line, sizeof line, "GPU memory: %.2f MiB live (peak %.2f MiB), %zu resources\n",
                  registry.totalBytes() / 1048576.0, registry.peakBytes() / 1048576.0, live.size());
    o += line;
    for (int c = 0; c < kCategoryCount; ++c) {
        const CategoryStats st = registry.stats(static_cast<ResourceCategory>(c));
        if (!st.count && !st.peakBytes) continue;
        std::snprintf(line, sizeof line, "  %-11s %9.2f MiB  peak %9.2f MiB  %4u\n",
                      categoryName(static_cast<ResourceCategory>(c)), st.bytes / 1048576.0, st.peakBytes / 1048576.0,
                      st.count);
        o += line;
    }
    std::vector<ResourceRecord> sorted = live;
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const ResourceRecord& a, const ResourceRecord& b) { return a.bytes > b.bytes; });
    for (int i = 0; i < top && i < static_cast<int>(sorted.size()); ++i) {
        const ResourceRecord& r = sorted[static_cast<std::size_t>(i)];
        std::snprintf(line, sizeof line, "    %-32s %-10s %5dx%-5d %-9s %8.2f MiB\n", r.name.c_str(),
                      categoryName(r.category), r.width, r.height, render::formatName(r.format), r.bytes / 1048576.0);
        o += line;
    }
    return o;
}

std::string gpuMemoryToJson(const GpuResourceRegistry& registry) {
    auto str = [](const std::string& s) {
        std::string o = "\"";
        for (char c : s) { if (c == '"' || c == '\\') o += '\\'; o += c; }
        return o + "\"";
    };
    const std::vector<ResourceRecord> live = registry.snapshot();
    std::string o = "{\"totalBytes\":" + std::to_string(registry.totalBytes()) +
                    ",\"peakBytes\":" + std::to_string(registry.peakBytes()) +
                    ",\"liveCount\":" + std::to_string(live.size()) + ",\"categories\":{";
    bool first = true;
    for (int c = 0; c < kCategoryCount; ++c) {
        const CategoryStats st = registry.stats(static_cast<ResourceCategory>(c));
        if (!st.count && !st.peakBytes) continue;
        o += (first ? "" : ",");
        first = false;
        o += str(categoryName(static_cast<ResourceCategory>(c))) + ":{\"bytes\":" + std::to_string(st.bytes) +
             ",\"peakBytes\":" + std::to_string(st.peakBytes) + ",\"count\":" + std::to_string(st.count) + "}";
    }
    o += "},\"resources\":[";
    for (std::size_t i = 0; i < live.size(); ++i) {
        const ResourceRecord& r = live[i];
        o += (i ? "," : "");
        o += "{\"id\":" + std::to_string(r.id) + ",\"name\":" + str(r.name) + ",\"category\":" +
             str(categoryName(r.category)) + ",\"kind\":" + str(kindName(r.kind)) + ",\"lifetime\":" +
             str(r.lifetime == Lifetime::Transient ? "transient" : "persistent") + ",\"width\":" +
             std::to_string(r.width) + ",\"height\":" + std::to_string(r.height) + ",\"depth\":" +
             std::to_string(r.depth) + ",\"format\":" + str(render::formatName(r.format)) + ",\"samples\":" +
             std::to_string(r.samples) + ",\"bytes\":" + std::to_string(r.bytes) + "}";
    }
    o += "]}";
    return o;
}

} // namespace fuhglgraphics::gpu
