#include "fuhglgraphics/shader/shader_library.hpp"
#include "fuhglgraphics/shader/embedded_shaders.hpp"

#include <cstring>
#include "fuhglgraphics/assets/asset_database.hpp"

#include <algorithm>
#include <fuhgl/gl/glsl_variants.hpp>
#include <fuhgl/gl/loader.hpp>
#include <fuhgl/gl/program.hpp>
#include <fuhgl/gl/shader.hpp>
#include <fuhgl/gl/types.hpp>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <regex>
#include <set>
#include <sstream>

namespace fs = std::filesystem;

namespace fuhglgraphics::shader {

const char* embeddedSource(const char* name) {
    std::size_t n = 0;
    const EmbeddedShader* e = embeddedShaders(&n);
    for (std::size_t i = 0; i < n; ++i)
        if (std::strcmp(e[i].name, name) == 0) return e[i].text;
    return "";
}


namespace {

constexpr fuhgl::gl::GLenum kNumProgramBinaryFormats = 0x87FE; // GL_NUM_PROGRAM_BINARY_FORMATS
constexpr int kMaxIncludeDepth = 32;

using Clock = std::chrono::steady_clock;
double msSince(Clock::time_point t0) { return std::chrono::duration<double, std::milli>(Clock::now() - t0).count(); }

std::string ltrim(const std::string& s) {
    std::size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    return s.substr(i);
}

bool startsWithDirective(const std::string& trimmed, const char* directive) {
    // "#include" / "# include" (whitespace after '#' is legal in GLSL)
    if (trimmed.empty() || trimmed[0] != '#') return false;
    std::size_t i = 1;
    while (i < trimmed.size() && (trimmed[i] == ' ' || trimmed[i] == '\t')) ++i;
    const std::size_t n = std::strlen(directive);
    if (trimmed.compare(i, n, directive) != 0) return false;
    const std::size_t e = i + n;
    return e == trimmed.size() || trimmed[e] == ' ' || trimmed[e] == '\t' || trimmed[e] == '"' || trimmed[e] == '<';
}

// "a/b/../c/./d.glsl" -> "a/c/d.glsl"
std::string normalizeName(const std::string& path) {
    std::vector<std::string> parts;
    std::string cur;
    auto flush = [&]() {
        if (cur.empty() || cur == ".") {
        } else if (cur == "..") {
            if (!parts.empty()) parts.pop_back();
        } else {
            parts.push_back(cur);
        }
        cur.clear();
    };
    for (char c : path) {
        if (c == '/' || c == '\\') flush();
        else cur += c;
    }
    flush();
    std::string out;
    for (std::size_t i = 0; i < parts.size(); ++i) out += (i ? "/" : "") + parts[i];
    return out;
}

std::string dirOf(const std::string& name) {
    const std::size_t p = name.find_last_of('/');
    return p == std::string::npos ? std::string() : name.substr(0, p);
}

std::vector<std::string> splitLines(const std::string& text) {
    std::vector<std::string> lines;
    std::string cur;
    for (char c : text) {
        if (c == '\n') {
            if (!cur.empty() && cur.back() == '\r') cur.pop_back();
            lines.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) lines.push_back(cur);
    return lines;
}

long long fileMtime(const std::string& path) {
    std::error_code ec;
    if (path.empty() || !fs::is_regular_file(path, ec)) return -1;
    const auto t = fs::last_write_time(path, ec);
    if (ec) return -1;
    return static_cast<long long>(t.time_since_epoch().count());
}

fuhgl::Shader::Type glStage(Stage s) {
    switch (s) {
    case Stage::Vertex: return fuhgl::Shader::Type::Vertex;
    case Stage::Fragment: return fuhgl::Shader::Type::Fragment;
    case Stage::Geometry: return fuhgl::Shader::Type::Geometry;
    case Stage::Compute: return fuhgl::Shader::Type::Compute;
    }
    return fuhgl::Shader::Type::Fragment;
}

} // namespace

const char* stageName(Stage s) {
    switch (s) {
    case Stage::Vertex: return "vertex";
    case Stage::Fragment: return "fragment";
    case Stage::Geometry: return "geometry";
    case Stage::Compute: return "compute";
    }
    return "?";
}

std::uint64_t hash64(const std::string& data, std::uint64_t seed) {
    std::uint64_t h = seed;
    for (unsigned char c : data) {
        h ^= c;
        h *= 1099511628211ull;
    }
    return h;
}

std::string PreprocessResult::location(int outputLine) const {
    if (outputLine < 1 || outputLine > static_cast<int>(lines.size())) return "?";
    const LineOrigin& o = lines[static_cast<std::size_t>(outputLine - 1)];
    if (o.file < 0 || o.file >= static_cast<int>(files.size())) return "<defines>:" + std::to_string(o.line);
    return files[static_cast<std::size_t>(o.file)] + ":" + std::to_string(o.line);
}

std::string mapCompilerLog(const std::string& log, const PreprocessResult& pp) {
    static const std::regex mesa(R"(^\s*(\d+):(\d+)\((\d+)\):\s*(.*)$)");        // 0:12(5): error: ...
    static const std::regex nvidia(R"(^\s*(\d+)\((\d+)\)\s*:\s*(.*)$)");          // 0(12) : error C1008: ...
    static const std::regex generic(R"(^\s*(ERROR|WARNING):\s*(\d+):(\d+):\s*(.*)$)"); // ERROR: 0:12: ...
    std::string out;
    for (const std::string& line : splitLines(log)) {
        std::smatch m;
        if (std::regex_match(line, m, mesa))
            out += pp.location(std::stoi(m[2].str())) + ":" + m[3].str() + ": " + m[4].str();
        else if (std::regex_match(line, m, nvidia))
            out += pp.location(std::stoi(m[2].str())) + ": " + m[3].str();
        else if (std::regex_match(line, m, generic))
            out += pp.location(std::stoi(m[3].str())) + ": " + m[1].str() + ": " + m[4].str();
        else
            out += line;
        out += '\n';
    }
    return out;
}

// --- library: sources -------------------------------------------------------------------

ShaderLibrary& ShaderLibrary::shared() {
    static ShaderLibrary* lib = new ShaderLibrary(); // intentionally leaked: outlives statics
    return *lib;
}

void ShaderLibrary::addSource(const std::string& name, std::string text) {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    embedded_[normalizeName(name)] = std::move(text);
}

bool ShaderLibrary::hasSource(const std::string& name) const {
    bool found = false;
    source(name, &found);
    return found;
}

std::string ShaderLibrary::overridePath(const std::string& name) const {
    if (sourceDir_.empty()) return {};
    return (fs::path(sourceDir_) / fs::path(normalizeName(name))).string();
}

std::string ShaderLibrary::source(const std::string& name, bool* found) const {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    const std::string n = normalizeName(name);
    const std::string path = overridePath(n);
    std::error_code ec;
    if (!path.empty() && fs::is_regular_file(path, ec)) {
        std::ifstream in(path, std::ios::binary);
        std::stringstream ss;
        ss << in.rdbuf();
        if (found) *found = true;
        return ss.str();
    }
    std::string fromDb;
    if (readFromAssets(n, fromDb)) {
        if (found) *found = true;
        return fromDb;
    }
    const auto it = embedded_.find(n);
    if (found) *found = it != embedded_.end();
    return it != embedded_.end() ? it->second : std::string();
}

void ShaderLibrary::attachAssets(assets::AssetDatabase* db, const std::string& pathPrefix, bool autoScan) {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    assets_ = db;
    assetPrefix_ = pathPrefix;
    assetAutoScan_ = autoScan;
    watched_.clear(); // stamps change meaning: re-read on the next build/poll
}

assets::AssetDatabase* ShaderLibrary::assets() const {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    return assets_;
}

bool ShaderLibrary::readFromAssets(const std::string& name, std::string& out) const {
    if (!assets_ || !assets_->isOpen()) return false;
    assets::AssetRecord rec;
    const std::string rel = assetPrefix_ + name;
    return assets_->findByPath(rel, rec) && assets_->readSource(rel, out);
}

long long ShaderLibrary::stampOf(const std::string& name) const {
    const long long m = fileMtime(overridePath(name));
    if (m != -1) return m;
    if (assets_ && assets_->isOpen()) {
        assets::AssetRecord rec;
        if (assets_->findByPath(assetPrefix_ + name, rec)) return static_cast<long long>(rec.contentHash & 0x7fffffffffffffffull);
    }
    return -1; // embedded
}

std::vector<std::string> ShaderLibrary::sourceNames() const {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    std::vector<std::string> names;
    for (const auto& kv : embedded_) names.push_back(kv.first);
    if (assets_ && assets_->isOpen()) {
        for (const assets::AssetRecord& r : assets_->records())
            if (r.type == assets::AssetType::Shader && r.path.compare(0, assetPrefix_.size(), assetPrefix_) == 0) {
                const std::string n = r.path.substr(assetPrefix_.size());
                if (!embedded_.count(n)) names.push_back(n);
            }
        std::sort(names.begin(), names.end());
    }
    return names;
}

void ShaderLibrary::setSourceDirectory(const std::string& dir) {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    sourceDir_ = dir;
    watched_.clear(); // re-read on the next build/poll
}

std::string ShaderLibrary::sourceDirectory() const {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    return sourceDir_;
}

int ShaderLibrary::exportSources(const std::string& dir) const {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    int n = 0;
    for (const auto& kv : embedded_) {
        const fs::path p = fs::path(dir) / fs::path(kv.first);
        std::error_code ec;
        fs::create_directories(p.parent_path(), ec);
        std::ofstream out(p, std::ios::binary | std::ios::trunc);
        if (!out) return -1;
        out << kv.second;
        ++n;
    }
    return n;
}

// --- preprocessing ------------------------------------------------------------------------

PreprocessResult ShaderLibrary::preprocess(const std::string& rootSource, const std::string& rootName,
                                           const std::vector<Define>& defines) const {
    PreprocessResult r;
    struct Line { std::string text; LineOrigin origin; };
    std::vector<Line> body;
    std::string versionLine;
    LineOrigin versionOrigin;
    std::set<std::string> once;
    std::vector<std::string> stack;
    bool failed = false;

    auto fileIndex = [&](const std::string& name) {
        for (std::size_t i = 0; i < r.files.size(); ++i)
            if (r.files[i] == name) return static_cast<int>(i);
        r.files.push_back(name);
        return static_cast<int>(r.files.size()) - 1;
    };
    auto fail = [&](const std::string& where, const std::string& msg) {
        if (!failed) r.error = where + ": " + msg;
        failed = true;
    };

    std::function<void(const std::string&, const std::string&, int)> process =
        [&](const std::string& text, const std::string& name, int depth) {
            if (failed) return;
            const int fi = fileIndex(name);
            stack.push_back(name);
            const std::vector<std::string> lines = splitLines(text);
            for (std::size_t i = 0; i < lines.size() && !failed; ++i) {
                const int ln = static_cast<int>(i) + 1;
                const std::string t = ltrim(lines[i]);
                if (startsWithDirective(t, "version")) {
                    if (versionLine.empty()) {
                        versionLine = lines[i];
                        versionOrigin = {fi, ln};
                    }
                    continue; // only the first #version survives (hoisted to the top)
                }
                if (startsWithDirective(t, "pragma") && t.find("once") != std::string::npos) {
                    once.insert(name);
                    continue;
                }
                if (startsWithDirective(t, "include")) {
                    const std::size_t a = t.find_first_of("\"<");
                    const char close = (a != std::string::npos && t[a] == '<') ? '>' : '"';
                    const std::size_t b = a == std::string::npos ? a : t.find(close, a + 1);
                    if (a == std::string::npos || b == std::string::npos) {
                        fail(name + ":" + std::to_string(ln), "malformed #include");
                        break;
                    }
                    const std::string inc = t.substr(a + 1, b - a - 1);
                    // relative to the including file first, then from the library root
                    std::string resolved = normalizeName(dirOf(name).empty() ? inc : dirOf(name) + "/" + inc);
                    bool found = false;
                    std::string incText = source(resolved, &found);
                    if (!found) {
                        resolved = normalizeName(inc);
                        incText = source(resolved, &found);
                    }
                    if (!found) {
                        fail(name + ":" + std::to_string(ln), "cannot open include \"" + inc + "\"");
                        break;
                    }
                    if (once.count(resolved)) continue;
                    for (const std::string& s : stack)
                        if (s == resolved) {
                            fail(name + ":" + std::to_string(ln), "include cycle via \"" + resolved + "\"");
                            break;
                        }
                    if (failed) break;
                    if (depth + 1 > kMaxIncludeDepth) {
                        fail(name + ":" + std::to_string(ln), "include depth > " + std::to_string(kMaxIncludeDepth));
                        break;
                    }
                    process(incText, resolved, depth + 1);
                    continue;
                }
                body.push_back({lines[i], {fi, ln}});
            }
            stack.pop_back();
        };
    process(rootSource, normalizeName(rootName.empty() ? std::string("<root>") : rootName), 0);
    if (failed) return r;

    std::string out;
    auto emit = [&](const std::string& text, LineOrigin o) {
        out += text;
        out += '\n';
        r.lines.push_back(o);
    };
    if (!versionLine.empty()) emit(versionLine, versionOrigin);
    for (std::size_t d = 0; d < defines.size(); ++d)
        emit("#define " + defines[d].name + (defines[d].value.empty() ? "" : " " + defines[d].value),
             {-1, static_cast<int>(d) + 1});
    for (const Line& l : body) emit(l.text, l.origin);
    r.text = std::move(out);
    r.ok = true;
    return r;
}

// --- programs -----------------------------------------------------------------------------

std::string ShaderLibrary::driverId() const {
    auto& f = fuhgl::gl::functions();
    if (!f.glGetString) return "?";
    auto str = [&](fuhgl::gl::GLenum e) {
        const auto* s = reinterpret_cast<const char*>(f.glGetString(e));
        return s ? std::string(s) : std::string();
    };
    return str(fuhgl::gl::GL_RENDERER) + "|" + str(fuhgl::gl::GL_VERSION);
}

bool ShaderLibrary::binariesSupported() const {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    return binarySupport_ == 1;
}

bool ShaderLibrary::loadBinary(fuhgl::Program& target, const Binary& b) {
    auto& f = fuhgl::gl::functions();
    f.glProgramBinary(target.id(), b.format, b.data.data(), static_cast<fuhgl::gl::GLsizei>(b.data.size()));
    fuhgl::gl::GLint ok = 0;
    f.glGetProgramiv(target.id(), fuhgl::gl::GL_LINK_STATUS, &ok);
    return ok != 0;
}

bool ShaderLibrary::storeBinary(fuhgl::Program& target, Binary& out) {
    auto& f = fuhgl::gl::functions();
    fuhgl::gl::GLint len = 0;
    f.glGetProgramiv(target.id(), fuhgl::gl::GL_PROGRAM_BINARY_LENGTH, &len);
    if (len <= 0) return false;
    out.data.resize(static_cast<std::size_t>(len));
    fuhgl::gl::GLsizei written = 0;
    fuhgl::gl::GLenum format = 0;
    f.glGetProgramBinary(target.id(), len, &written, &format, out.data.data());
    if (written <= 0) return false;
    out.data.resize(static_cast<std::size_t>(written));
    out.format = format;
    return true;
}

std::string ShaderLibrary::diskPath(std::uint64_t key) const {
    char name[32];
    std::snprintf(name, sizeof name, "%016llx.fggbin", static_cast<unsigned long long>(key));
    return (fs::path(binaryDir_) / name).string();
}

namespace {
struct DiskHeader {
    char magic[4] = {'F', 'G', 'G', 'B'};
    std::uint32_t version = 1;
    std::uint32_t format = 0;
    std::uint32_t size = 0;
    std::uint64_t key = 0;
};
} // namespace

bool ShaderLibrary::readDisk(std::uint64_t key, Binary& out) const {
    if (binaryDir_.empty()) return false;
    std::ifstream in(diskPath(key), std::ios::binary);
    if (!in) return false;
    DiskHeader h;
    in.read(reinterpret_cast<char*>(&h), sizeof h);
    if (!in || std::memcmp(h.magic, "FGGB", 4) != 0 || h.version != 1 || h.key != key || h.size == 0 ||
        h.size > (64u << 20))
        return false;
    out.format = h.format;
    out.data.resize(h.size);
    in.read(reinterpret_cast<char*>(out.data.data()), static_cast<std::streamsize>(h.size));
    return static_cast<bool>(in);
}

void ShaderLibrary::writeDisk(std::uint64_t key, const Binary& b) {
    if (binaryDir_.empty()) return;
    std::error_code ec;
    fs::create_directories(binaryDir_, ec);
    const std::string path = diskPath(key);
    const std::string tmp = path + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return;
        DiskHeader h;
        h.format = b.format;
        h.size = static_cast<std::uint32_t>(b.data.size());
        h.key = key;
        out.write(reinterpret_cast<const char*>(&h), sizeof h);
        out.write(reinterpret_cast<const char*>(b.data.data()), static_cast<std::streamsize>(b.data.size()));
        if (!out) return;
    }
    fs::rename(tmp, path, ec); // atomic replace: readers never see a half-written file
    if (!ec) ++stats_.diskWrites;
}

void ShaderLibrary::watch(const std::string& name) {
    watched_[name] = stampOf(name); // -1 = embedded (no override file / database entry)
}

bool ShaderLibrary::build(fuhgl::Program& target, const ProgramDesc& desc, std::string* log) {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    ++stats_.builds;
    auto failWith = [&](const std::string& msg) {
        ++stats_.failures;
        lastError_ = desc.name + ": " + msg;
        if (log) *log = lastError_;
        std::fprintf(stderr, "ShaderLibrary: %s\n", lastError_.c_str());
        return false;
    };
    if (!target.id()) return failWith("target program not created");
    auto& f = fuhgl::gl::functions();
    if (binarySupport_ < 0) {
        fuhgl::gl::GLint formats = 0;
        if (f.glGetIntegerv) f.glGetIntegerv(kNumProgramBinaryFormats, &formats);
        binarySupport_ = (formats > 0 && f.glProgramBinary && f.glGetProgramBinary && f.glGetProgramiv) ? 1 : 0;
    }

    // preprocess every stage; the cache key covers the final texts + the driver
    std::vector<PreprocessResult> pps;
    std::string keyText = driverId();
    // PI-3: sources are converted per GLSL target inside fuhgl::Shader::compile(); a forced or
    // automatic non-330 target must not reuse a binary of another one. 330 keeps the old key.
    if (const fuhgl::gl::GlslTarget t = fuhgl::gl::activeGlslTarget(); t != fuhgl::gl::GlslTarget::Glsl330) {
        keyText += "|glsl=";
        keyText += fuhgl::gl::glslTargetName(t);
    }
    std::vector<std::string> deps;
    for (const StageDesc& sd : desc.stages) {
        PreprocessResult pp = preprocess(sd.source, sd.name.empty() ? desc.name : sd.name, desc.defines);
        if (!pp.ok) return failWith(pp.error);
        keyText += '\n';
        keyText += stageName(sd.stage);
        keyText += '\n';
        keyText += pp.text;
        for (const std::string& file : pp.files) {
            bool known = false;
            for (const std::string& d : deps) known = known || d == file;
            if (!known) deps.push_back(file);
        }
        pps.push_back(std::move(pp));
    }
    deps_[desc.name] = deps;
    for (const std::string& d : deps) watch(d);
    const std::uint64_t key = hash64(keyText);

    // 1) cached binary (memory, then disk)
    if (binarySupport_ == 1) {
        const auto t0 = Clock::now();
        if (memoryCache_) {
            const auto it = binaries_.find(key);
            if (it != binaries_.end()) {
                if (loadBinary(target, it->second)) {
                    ++stats_.memoryHits;
                    stats_.loadMs += msSince(t0);
                    return true;
                }
                ++stats_.binaryRejects;
                binaries_.erase(it);
            }
        }
        Binary b;
        if (readDisk(key, b)) {
            if (loadBinary(target, b)) {
                ++stats_.diskHits;
                stats_.loadMs += msSince(t0);
                if (memoryCache_) binaries_[key] = std::move(b);
                return true;
            }
            ++stats_.binaryRejects;
            std::error_code ec;
            fs::remove(diskPath(key), ec);
        }
    }

    // 2) compile + link
    const auto t0 = Clock::now();
    std::vector<fuhgl::Shader> shaders;
    shaders.reserve(desc.stages.size());
    for (std::size_t i = 0; i < desc.stages.size(); ++i) {
        fuhgl::Shader s(glStage(desc.stages[i].stage));
        if (!s.compile(pps[i].text.c_str()))
            return failWith(std::string(stageName(desc.stages[i].stage)) + " shader:\n" +
                            mapCompilerLog(s.infoLog(), pps[i]));
        target.attach(s);
        shaders.push_back(std::move(s));
    }
    const bool wantBinary = binarySupport_ == 1 && (memoryCache_ || !binaryDir_.empty());
    if (wantBinary) target.setParameteri(fuhgl::gl::GL_PROGRAM_BINARY_RETRIEVABLE_HINT, 1);
    if (!target.link()) return failWith("link:\n" + target.infoLog());
    ++stats_.compiles;
    stats_.compileMs += msSince(t0);
    if (wantBinary) {
        Binary b;
        if (storeBinary(target, b)) {
            writeDisk(key, b);
            if (memoryCache_) binaries_[key] = std::move(b);
        }
    }
    return true;
}

void ShaderLibrary::setMemoryCacheEnabled(bool on) {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    memoryCache_ = on;
    if (!on) binaries_.clear();
}
bool ShaderLibrary::memoryCacheEnabled() const { std::lock_guard<std::recursive_mutex> l(mutex_); return memoryCache_; }
void ShaderLibrary::setBinaryCacheDirectory(const std::string& dir) {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    binaryDir_ = dir;
}
std::string ShaderLibrary::binaryCacheDirectory() const { std::lock_guard<std::recursive_mutex> l(mutex_); return binaryDir_; }
void ShaderLibrary::clearMemoryCache() { std::lock_guard<std::recursive_mutex> l(mutex_); binaries_.clear(); }
std::size_t ShaderLibrary::memoryCacheBytes() const {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    std::size_t b = 0;
    for (const auto& kv : binaries_) b += kv.second.data.size();
    return b;
}

void ShaderLibrary::watchSource(const std::string& name) {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    watch(normalizeName(name));
}

bool ShaderLibrary::pollChanges() {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    bool changed = false;
    if (assets_ && assetAutoScan_ && assets_->isOpen()) assets_->scan();
    for (auto& kv : watched_) {
        const long long now = stampOf(kv.first);
        if (now != kv.second) {
            kv.second = now;
            changed = true;
        }
    }
    if (changed) ++generation_;
    return changed;
}

std::uint64_t ShaderLibrary::generation() const { std::lock_guard<std::recursive_mutex> l(mutex_); return generation_; }

std::vector<std::string> ShaderLibrary::dependenciesOf(const std::string& programName) const {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    const auto it = deps_.find(programName);
    return it == deps_.end() ? std::vector<std::string>{} : it->second;
}

ShaderStats ShaderLibrary::stats() const { std::lock_guard<std::recursive_mutex> l(mutex_); return stats_; }
void ShaderLibrary::resetStats() { std::lock_guard<std::recursive_mutex> l(mutex_); stats_ = ShaderStats{}; }
std::string ShaderLibrary::lastError() const { std::lock_guard<std::recursive_mutex> l(mutex_); return lastError_; }

} // namespace fuhglgraphics::shader
