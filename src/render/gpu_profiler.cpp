#include "fuhglgraphics/render/gpu_profiler.hpp"

#include <fuhgl/gl/debug.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/gl/loader.hpp>
#include <fuhgl/gl/types.hpp>

#include <chrono>
#include <cstdio>

namespace fuhglgraphics::render {

namespace {

using Clock = std::chrono::steady_clock;

double msBetween(Clock::time_point a, Clock::time_point b) {
    return std::chrono::duration<double, std::milli>(b - a).count();
}

void appendJsonString(std::string& out, const std::string& s) {
    out += '"';
    for (char c : s) {
        if (c == '"' || c == '\\') { out += '\\'; out += c; }
        else if (static_cast<unsigned char>(c) < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); out += b; }
        else out += c;
    }
    out += '"';
}

void appendNumber(std::string& out, double v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.4f", v);
    out += b;
}

} // namespace

// --- FrameProfile / ProfileAccumulator (pure CPU) --------------------------------------

const ProfileScope* FrameProfile::find(const std::string& name) const {
    for (const ProfileScope& s : scopes)
        if (s.name == name) return &s;
    return nullptr;
}

const ScopeAverage* ProfileAccumulator::find(const std::string& name) const {
    for (const ScopeAverage& s : scopes_)
        if (s.name == name) return &s;
    return nullptr;
}

void ProfileAccumulator::update(ScopeAverage& out, Samples& h, double cpu, double gpu) {
    // ring of the last window_ samples; GPU samples of -1 (unavailable) are stored as such
    if (h.cpu.size() < window_) {
        h.cpu.push_back(cpu);
        h.gpu.push_back(gpu);
    } else {
        h.cpu[h.next] = cpu;
        h.gpu[h.next] = gpu;
        h.next = (h.next + 1) % window_;
    }
    double cs = 0.0, cm = 0.0, gs = 0.0, gm = -1.0;
    std::size_t gn = 0;
    for (std::size_t k = 0; k < h.cpu.size(); ++k) {
        cs += h.cpu[k];
        cm = h.cpu[k] > cm ? h.cpu[k] : cm;
        if (h.gpu[k] >= 0.0) {
            gs += h.gpu[k];
            gm = h.gpu[k] > gm ? h.gpu[k] : gm;
            ++gn;
        }
    }
    out.cpuMs = cs / static_cast<double>(h.cpu.size());
    out.cpuMaxMs = cm;
    out.gpuMs = gn ? gs / static_cast<double>(gn) : -1.0;
    out.gpuMaxMs = gm;
    ++out.samples;
}

void ProfileAccumulator::add(const FrameProfile& frame) {
    if (!frame.valid()) return;
    update(frameStats_, frameHistory_, frame.cpuMs, frame.gpuMs);
    ++frames_;
    for (const ProfileScope& s : frame.scopes) {
        std::size_t idx = scopes_.size();
        for (std::size_t k = 0; k < scopes_.size(); ++k)
            if (scopes_[k].name == s.name) { idx = k; break; }
        if (idx == scopes_.size()) {
            ScopeAverage a;
            a.name = s.name;
            a.depth = s.depth;
            scopes_.push_back(std::move(a));
            history_.emplace_back();
        }
        update(scopes_[idx], history_[idx], s.cpuMs, s.gpuMs);
    }
}

// --- GpuProfiler ----------------------------------------------------------------------

struct GpuProfiler::Impl {
    struct Scope {
        std::string name;
        int depth = 0, parent = -1;
        Clock::time_point cpuBegin, cpuEnd;
        int qBegin = -1, qEnd = -1; // indices into Slot::queries
    };
    struct Slot {
        bool pending = false;
        std::uint64_t frame = 0;
        Clock::time_point cpuBegin, cpuEnd;
        int qFrameBegin = -1, qFrameEnd = -1;
        std::vector<Scope> scopes;
        std::vector<fuhgl::gl::GLuint> queries; // pool, grows on demand
        int used = 0;
        FrameCounters counters;
    };
    bool gl = false;      // GL calls allowed (debug groups)
    bool timers = false;  // timer queries usable
    std::vector<Slot> slots;
    int cur = -1;         // slot being recorded, -1 = outside a frame
    std::vector<int> stack;
    std::uint64_t frameCount = 0;

    int timestamp(Slot& s) {
        if (!timers) return -1;
        auto& f = fuhgl::gl::functions();
        if (s.used == static_cast<int>(s.queries.size())) {
            fuhgl::gl::GLuint id = 0;
            f.glGenQueries(1, &id);
            if (!id) return -1;
            s.queries.push_back(id);
        }
        const int idx = s.used++;
        f.glQueryCounter(s.queries[idx], fuhgl::gl::GL_TIMESTAMP);
        return idx;
    }

    // true + values when both queries resolved; never blocks unless `wait`
    bool readPair(const Slot& s, int a, int b, bool wait, double& msOut) const {
        if (a < 0 || b < 0) return false;
        auto& f = fuhgl::gl::functions();
        if (!wait) {
            fuhgl::gl::GLuint64 avail = 0;
            f.glGetQueryObjectui64v(s.queries[b], fuhgl::gl::GL_QUERY_RESULT_AVAILABLE, &avail);
            if (!avail) return false;
        }
        fuhgl::gl::GLuint64 ta = 0, tb = 0;
        f.glGetQueryObjectui64v(s.queries[a], fuhgl::gl::GL_QUERY_RESULT, &ta);
        f.glGetQueryObjectui64v(s.queries[b], fuhgl::gl::GL_QUERY_RESULT, &tb);
        msOut = tb >= ta ? static_cast<double>(tb - ta) * 1e-6 : 0.0;
        return true;
    }

    FrameProfile resolve(Slot& s, bool wait) {
        FrameProfile p;
        p.frame = s.frame;
        p.cpuMs = msBetween(s.cpuBegin, s.cpuEnd);
        p.counters = s.counters;
        // the frame-end timestamp is written last: when it is available all are
        double gpu = -1.0;
        const bool gpuOk = readPair(s, s.qFrameBegin, s.qFrameEnd, wait, gpu);
        p.gpuMs = gpuOk ? gpu : -1.0;
        p.scopes.reserve(s.scopes.size());
        for (const Scope& sc : s.scopes) {
            ProfileScope ps;
            ps.name = sc.name;
            ps.depth = sc.depth;
            ps.parent = sc.parent;
            ps.cpuMs = msBetween(sc.cpuBegin, sc.cpuEnd);
            double ms = -1.0;
            if (gpuOk && readPair(s, sc.qBegin, sc.qEnd, true, ms)) ps.gpuMs = ms;
            p.scopes.push_back(std::move(ps));
        }
        s.pending = false;
        return p;
    }

    void release() {
        if (timers) {
            auto& f = fuhgl::gl::functions();
            for (Slot& s : slots)
                if (!s.queries.empty())
                    f.glDeleteQueries(static_cast<fuhgl::gl::GLsizei>(s.queries.size()), s.queries.data());
        }
        slots.clear();
        cur = -1;
        stack.clear();
    }
};

GpuProfiler::GpuProfiler() : impl_(std::make_unique<Impl>()) {}
GpuProfiler::~GpuProfiler() { if (impl_) impl_->release(); } // like all GL wrappers: context current
GpuProfiler::GpuProfiler(GpuProfiler&&) noexcept = default;
GpuProfiler& GpuProfiler::operator=(GpuProfiler&&) noexcept = default;

void GpuProfiler::create(bool useGl, int framesInFlight) {
    destroy();
    Impl& im = *impl_;
    im.gl = useGl;
    if (useGl) {
        auto& f = fuhgl::gl::functions();
        // PI-4: timer queries are optional. Pi 4 (Mesa V3D, GL 3.1) may lack GL_ARB_timer_query; a loader
        // that resolved the entry points anyway must not make the profiler issue unsupported calls.
        im.timers = f.glGenQueries && f.glDeleteQueries && f.glQueryCounter && f.glGetQueryObjectui64v &&
                    fuhgl::gl::queryDeviceInfo().features.timerQuery;
        // WG2a: the profiler brackets scopes with GL_TIMESTAMP queries. A driver may offer timer
        // queries but no timestamps: Chrome's EXT_disjoint_timer_query_webgl2 reports 0 counter
        // bits for GL_TIMESTAMP and every timestamp reads 0. Ask for the bits (on GLES/WebGL via
        // the extension entry point; WebGL 2's core getQuery does not know GL_TIMESTAMP).
        if (im.timers) {
            using GetQueryiv = void (*)(fuhgl::gl::GLenum, fuhgl::gl::GLenum, fuhgl::gl::GLint*);
            GetQueryiv getQueryiv = f.glGetQueryiv;
#if defined(FUHGL_GL_API_FAMILY_W2A)
            if (fuhgl::gl::api().es())
                getQueryiv = reinterpret_cast<GetQueryiv>(fuhgl::gl::procAddress("glGetQueryivEXT"));
#endif
            bool es = false;
#if defined(FUHGL_GL_API_FAMILY_W2A)
            es = fuhgl::gl::api().es();
#endif
            fuhgl::gl::GLint bits = -1;
            if (getQueryiv) getQueryiv(fuhgl::gl::GL_TIMESTAMP, fuhgl::gl::GL_QUERY_COUNTER_BITS, &bits);
            // desktop GL: -1 (not queryable) keeps the old behaviour; GLES/WebGL: only measured
            // with timestamp bits, because browsers commonly disable timestamps
            if (bits == 0 || (es && bits < 0)) im.timers = false;
        }
    } else {
        im.timers = false;
    }
    im.slots.resize(static_cast<std::size_t>(framesInFlight < 1 ? 1 : framesInFlight));
    latest_ = FrameProfile{};
    averages_.clear();
}

void GpuProfiler::destroy() { impl_->release(); impl_->timers = false; }

bool GpuProfiler::gpuTimingAvailable() const { return impl_->timers; }

void GpuProfiler::beginFrame() {
    current_ = FrameCounters{};
    Impl& im = *impl_;
    if (!enabled_ || im.slots.empty()) return;
    const int slot = static_cast<int>(im.frameCount % im.slots.size());
    Impl::Slot& s = im.slots[static_cast<std::size_t>(slot)];
    if (s.pending) { // the slot's frame from framesInFlight frames ago: resolve without waiting
        latest_ = im.resolve(s, false);
        averages_.add(latest_);
    }
    ++im.frameCount;
    im.cur = slot;
    im.stack.clear();
    s.frame = im.frameCount;
    s.scopes.clear();
    s.used = 0;
    s.cpuBegin = Clock::now();
    s.qFrameBegin = im.timestamp(s);
    s.qFrameEnd = -1;
}

void GpuProfiler::endFrame() {
    Impl& im = *impl_;
    if (!enabled_ || im.cur < 0) return;
    while (!im.stack.empty()) pop(); // unbalanced push(): close the remaining scopes
    Impl::Slot& s = im.slots[static_cast<std::size_t>(im.cur)];
    s.qFrameEnd = im.timestamp(s);
    s.cpuEnd = Clock::now();
    s.counters = current_;
    s.pending = true;
    im.cur = -1;
    if (!im.timers) { // CPU-only: nothing to wait for
        latest_ = im.resolve(s, true);
        averages_.add(latest_);
    }
}

void GpuProfiler::push(const char* name) {
    Impl& im = *impl_;
    if (!enabled_ || im.cur < 0) return;
    Impl::Slot& s = im.slots[static_cast<std::size_t>(im.cur)];
    Impl::Scope sc;
    sc.name = name ? name : "";
    sc.depth = static_cast<int>(im.stack.size());
    sc.parent = im.stack.empty() ? -1 : im.stack.back();
    if (im.gl && debugGroups_) fuhgl::gl::pushDebugGroup(fuhgl::gl::GL_DEBUG_SOURCE_APPLICATION, 0, sc.name.c_str());
    sc.cpuBegin = Clock::now();
    sc.qBegin = im.timestamp(s);
    im.stack.push_back(static_cast<int>(s.scopes.size()));
    s.scopes.push_back(std::move(sc));
}

void GpuProfiler::pop() {
    Impl& im = *impl_;
    if (!enabled_ || im.cur < 0 || im.stack.empty()) return;
    Impl::Slot& s = im.slots[static_cast<std::size_t>(im.cur)];
    Impl::Scope& sc = s.scopes[static_cast<std::size_t>(im.stack.back())];
    im.stack.pop_back();
    sc.qEnd = im.timestamp(s);
    sc.cpuEnd = Clock::now();
    if (im.gl && debugGroups_) fuhgl::gl::popDebugGroup();
}

void GpuProfiler::flush() {
    Impl& im = *impl_;
    if (im.slots.empty()) return;
    // resolve oldest -> newest so latest_ ends on the most recent frame
    const std::size_t n = im.slots.size();
    for (std::size_t k = 0; k < n; ++k) {
        Impl::Slot& s = im.slots[(im.frameCount + k) % n];
        if (s.pending && static_cast<int>((im.frameCount + k) % n) != im.cur) {
            latest_ = im.resolve(s, true);
            averages_.add(latest_);
        }
    }
}

// --- formatting -----------------------------------------------------------------------

std::string formatFrameProfile(const FrameProfile& f) {
    std::string out;
    char line[256];
    char gpuBuf[32] = "n/a";
    if (f.gpuMs >= 0.0) std::snprintf(gpuBuf, sizeof gpuBuf, "%.3f ms", f.gpuMs);
    std::snprintf(line, sizeof line, "Frame %llu  cpu %.3f ms  gpu %s  draws %u  tris %llu  passes %u (+%u skipped)\n",
                  static_cast<unsigned long long>(f.frame), f.cpuMs, gpuBuf, f.counters.drawCalls,
                  static_cast<unsigned long long>(f.counters.triangles), f.counters.passesRun,
                  f.counters.passesSkipped);
    out += line;
    for (const ProfileScope& s : f.scopes) {
        std::string indent(static_cast<std::size_t>(s.depth + 1) * 2, ' ');
        if (s.gpuMs >= 0.0)
            std::snprintf(line, sizeof line, "%s%-20s cpu %8.3f ms  gpu %8.3f ms\n", indent.c_str(), s.name.c_str(),
                          s.cpuMs, s.gpuMs);
        else
            std::snprintf(line, sizeof line, "%s%-20s cpu %8.3f ms  gpu      n/a\n", indent.c_str(), s.name.c_str(),
                          s.cpuMs);
        out += line;
    }
    return out;
}

std::string frameProfileToJson(const FrameProfile& f) {
    std::string o = "{\"frame\":" + std::to_string(f.frame) + ",\"cpuMs\":";
    appendNumber(o, f.cpuMs);
    o += ",\"gpuMs\":";
    appendNumber(o, f.gpuMs);
    o += ",\"counters\":{\"drawCalls\":" + std::to_string(f.counters.drawCalls) +
         ",\"triangles\":" + std::to_string(f.counters.triangles) +
         ",\"instances\":" + std::to_string(f.counters.instances) +
         ",\"passesRun\":" + std::to_string(f.counters.passesRun) +
         ",\"passesSkipped\":" + std::to_string(f.counters.passesSkipped) +
         ",\"materialSlots\":" + std::to_string(f.counters.materialSlots) +
         ",\"instanceBatches\":" + std::to_string(f.counters.instanceBatches) + "},\"scopes\":[";
    for (std::size_t i = 0; i < f.scopes.size(); ++i) {
        const ProfileScope& s = f.scopes[i];
        if (i) o += ',';
        o += "{\"name\":";
        appendJsonString(o, s.name);
        o += ",\"depth\":" + std::to_string(s.depth) + ",\"parent\":" + std::to_string(s.parent) + ",\"cpuMs\":";
        appendNumber(o, s.cpuMs);
        o += ",\"gpuMs\":";
        appendNumber(o, s.gpuMs);
        o += '}';
    }
    o += "]}";
    return o;
}

} // namespace fuhglgraphics::render
