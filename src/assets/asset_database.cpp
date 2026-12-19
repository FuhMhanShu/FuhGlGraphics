#include "fuhglgraphics/assets/asset_database.hpp"
#include <fuhglgraphics/threading.hpp>

#include "fuhglgraphics/assets/gltf_pack.hpp"
#include "fuhglgraphics/assets/mesh_pack.hpp"
#include "fuhglgraphics/io/gltf.hpp"
#include "fuhglgraphics/io/image.hpp"
#include "fuhglgraphics/io/json.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <set>
#include <sstream>

namespace fs = std::filesystem;

namespace fuhglgraphics::assets {

namespace {

constexpr const char* kMetaExt = ".fggmeta";

std::uint64_t fnv1a(const unsigned char* d, std::size_t n, std::uint64_t h = 1469598103934665603ull) {
    for (std::size_t i = 0; i < n; ++i) {
        h ^= d[i];
        h *= 1099511628211ull;
    }
    return h;
}
std::uint64_t fnv1a(const std::string& s, std::uint64_t h = 1469598103934665603ull) {
    return fnv1a(reinterpret_cast<const unsigned char*>(s.data()), s.size(), h);
}

std::string hex64(std::uint64_t v) {
    char b[17];
    std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(v));
    return b;
}
std::uint64_t parseHex64(const std::string& s) {
    std::uint64_t v = 0;
    for (char c : s) {
        v <<= 4;
        if (c >= '0' && c <= '9') v |= static_cast<std::uint64_t>(c - '0');
        else if (c >= 'a' && c <= 'f') v |= static_cast<std::uint64_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= static_cast<std::uint64_t>(c - 'A' + 10);
        else return 0;
    }
    return v;
}

bool readFile(const fs::path& p, std::vector<unsigned char>& out) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}
bool writeFile(const fs::path& p, const unsigned char* d, std::size_t n) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    const fs::path tmp = p.string() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write(reinterpret_cast<const char*>(d), static_cast<std::streamsize>(n));
        if (!out) return false;
    }
    fs::rename(tmp, p, ec);
    return !ec;
}

long long mtimeOf(const fs::path& p) {
    std::error_code ec;
    const auto t = fs::last_write_time(p, ec);
    return ec ? 0 : static_cast<long long>(t.time_since_epoch().count());
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string normalizeRel(const std::string& p) {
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
    for (char c : p) {
        if (c == '/' || c == '\\') flush();
        else cur += c;
    }
    flush();
    std::string out;
    for (std::size_t i = 0; i < parts.size(); ++i) out += (i ? "/" : "") + parts[i];
    return out;
}

std::string dirOf(const std::string& rel) {
    const std::size_t p = rel.find_last_of('/');
    return p == std::string::npos ? std::string() : rel.substr(0, p);
}

// --- built-in importers -----------------------------------------------------------------

bool importPassThrough(ImportContext& ctx) {
    ctx.derived = ctx.source;
    return true;
}

// #include resolution (recursive, #pragma once semantics: each file inlined once); every
// included file becomes a dependency of the root asset
bool inlineIncludes(ImportContext& ctx, const std::string& rel, const std::string& text, std::set<std::string>& seen,
                    std::vector<std::string>& stack, std::string& out) {
    if (std::find(stack.begin(), stack.end(), rel) != stack.end()) {
        ctx.error = "include cycle via " + rel;
        return false;
    }
    if (stack.size() > 32) {
        ctx.error = "include depth > 32 at " + rel;
        return false;
    }
    stack.push_back(rel);
    std::istringstream in(text);
    std::string line;
    int ln = 0;
    while (std::getline(in, line)) {
        ++ln;
        std::size_t i = 0;
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
        if (line.compare(i, 8, "#include") == 0) {
            const std::size_t a = line.find('"', i);
            const std::size_t b = a == std::string::npos ? a : line.find('"', a + 1);
            if (a == std::string::npos || b == std::string::npos) {
                ctx.error = rel + ":" + std::to_string(ln) + ": malformed #include";
                return false;
            }
            const std::string target = normalizeRel(dirOf(rel).empty() ? line.substr(a + 1, b - a - 1)
                                                                         : dirOf(rel) + "/" + line.substr(a + 1, b - a - 1));
            if (seen.count(target)) continue;
            seen.insert(target);
            std::vector<unsigned char> bytes;
            if (!ctx.readDependency(target, bytes, false)) {
                ctx.error = rel + ":" + std::to_string(ln) + ": cannot open include \"" + target + "\"";
                return false;
            }
            if (!inlineIncludes(ctx, target, std::string(bytes.begin(), bytes.end()), seen, stack, out)) return false;
            continue;
        }
        if (line.find("#pragma once") != std::string::npos) continue;
        out += line;
        out += '\n';
    }
    stack.pop_back();
    return true;
}

bool importShader(ImportContext& ctx) {
    std::set<std::string> seen{ctx.path};
    std::vector<std::string> stack;
    std::string out;
    if (!inlineIncludes(ctx, ctx.path, std::string(ctx.source.begin(), ctx.source.end()), seen, stack, out))
        return false;
    ctx.derived.assign(out.begin(), out.end());
    return true;
}

// .gltf: external buffer/image URIs are dependencies (a changed .bin re-imports the asset)
// B4b version 2: the derived data is the packed geometry (mesh_pack.hpp "FGGM"), so GPU
// assets are created from content-hash keyed, incrementally re-imported bytes instead of
// re-parsing the glTF source. External buffer/image URIs stay tracked as dependencies.
// B4e version 3: the derived blob additionally carries the "FGGX" trailer (gltf_pack.hpp):
// materials, the decoded images they use (embedded GLB images included) and the animation
// clips, so GpuAssets::requestMaterials/requestAnimations work from derived bytes only.
bool importGltf(ImportContext& ctx) {
    const std::string ext = lower(fs::path(ctx.path).extension().string());
    if (ext == ".gltf") {
        io::Json doc;
        std::string err;
        if (!io::parseJson(std::string(ctx.source.begin(), ctx.source.end()), doc, &err)) {
            ctx.error = "glTF JSON: " + err;
            return false;
        }
        for (const char* section : {"buffers", "images"}) {
            const io::Json& arr = doc.at(section);
            for (std::size_t i = 0; i < arr.size(); ++i) {
                const std::string uri = arr[i].at("uri").asString();
                if (uri.empty() || uri.rfind("data:", 0) == 0) continue;
                std::vector<unsigned char> dep;
                if (!ctx.readDependency(uri, dep, true)) {
                    ctx.error = "missing glTF " + std::string(section) + " uri \"" + uri + "\"";
                    return false;
                }
            }
        }
    }
    io::GltfAsset asset;
    if (!io::loadGltf((fs::path(ctx.root) / ctx.path).string(), asset, &ctx.error)) return false;
    std::vector<fuhgl::render::MeshData> primitives;
    for (const io::GltfMesh& mesh : asset.meshes)
        primitives.insert(primitives.end(), mesh.primitives.begin(), mesh.primitives.end());
    ctx.derived = packMeshDataList(primitives);
    appendGltfExtras(ctx.derived, buildGltfExtras(asset)); // B4e: materials + decoded images + clips
    return true;
}

// PNG/JPEG textures: decoded (io::decodeImage, Qt-free) into the "FGGT" RGBA8 layout, so
// the derived bytes are content-hash keyed and GpuAssets::requestTexture() uploads them
// without touching the source again. A source that already is an "FGGT" blob passes through.
bool importTexture(ImportContext& ctx) {
    int w = 0, h = 0;
    if (textureHeaderFromDerived(ctx.source, w, h)) {
        ctx.derived = ctx.source;
        return true;
    }
    io::ImageData img;
    if (!io::decodeImage(ctx.source, img, &ctx.error)) return false;
    ctx.derived = packTextureRGBA8(img.width, img.height, img.rgba);
    if (ctx.derived.empty()) {
        ctx.error = "texture: invalid decoded image";
        return false;
    }
    return true;
}

} // namespace

// --- AssetId ------------------------------------------------------------------------------

std::string AssetId::str() const { return hex64(hi) + hex64(lo); }

AssetId AssetId::parse(const std::string& s) {
    AssetId id;
    if (s.size() != 32) return id;
    for (char c : s)
        if (!std::isxdigit(static_cast<unsigned char>(c))) return id;
    id.hi = parseHex64(s.substr(0, 16));
    id.lo = parseHex64(s.substr(16));
    return id;
}

AssetId AssetId::generate() {
    static std::mutex m;
    static std::mt19937_64 rng{std::random_device{}() ^ (static_cast<std::uint64_t>(std::random_device{}()) << 32)};
    std::lock_guard<std::mutex> l(m);
    AssetId id;
    while (!id.valid()) {
        id.hi = rng();
        id.lo = rng();
    }
    return id;
}

const char* assetTypeName(AssetType t) {
    switch (t) {
    case AssetType::Unknown: return "unknown";
    case AssetType::Shader: return "shader";
    case AssetType::Gltf: return "gltf";
    case AssetType::Texture: return "texture";
    case AssetType::Scene: return "scene";
    case AssetType::Material: return "material";
    case AssetType::Data: return "data";
    case AssetType::Generated: return "generated";
    }
    return "?";
}

AssetType assetTypeFromPath(const std::string& path) {
    const std::string e = lower(fs::path(path).extension().string());
    if (e == ".glsl" || e == ".vert" || e == ".frag" || e == ".geom" || e == ".comp") return AssetType::Shader;
    if (e == ".gltf" || e == ".glb") return AssetType::Gltf;
    if (e == ".png" || e == ".jpg" || e == ".jpeg" || e == ".tga" || e == ".hdr" || e == ".ktx" || e == ".ktx2")
        return AssetType::Texture;
    if (e == ".fggscene" || e == ".scene") return AssetType::Scene;
    if (e == ".fggmat" || e == ".mat") return AssetType::Material;
    if (e == ".fgasset") return AssetType::Generated;
    if (e == ".json" || e == ".bin" || e == ".raw") return AssetType::Data;
    return AssetType::Unknown;
}

std::vector<std::string> shaderIncludes(const std::string& source) {
    std::vector<std::string> out;
    std::istringstream in(source);
    std::string line;
    while (std::getline(in, line)) {
        std::size_t i = 0;
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
        if (line.compare(i, 8, "#include") != 0) continue;
        const std::size_t a = line.find('"', i);
        const std::size_t b = a == std::string::npos ? a : line.find('"', a + 1);
        if (b == std::string::npos) continue;
        const std::string t = line.substr(a + 1, b - a - 1);
        if (std::find(out.begin(), out.end(), t) == out.end()) out.push_back(t);
    }
    return out;
}

bool ImportContext::readDependency(const std::string& p, std::vector<unsigned char>& out, bool relativeToSource) {
    const std::string rel = normalizeRel(relativeToSource && !dirOf(path).empty() ? dirOf(path) + "/" + p : p);
    if (!readFile(fs::path(root) / rel, out)) return false;
    if (std::find(dependencies.begin(), dependencies.end(), rel) == dependencies.end()) dependencies.push_back(rel);
    return true;
}

// --- database -------------------------------------------------------------------------------

struct AssetDatabase::Impl {
    fs::path root, cache;
    bool open = false;
    std::map<std::string, Importer> importers; // extension -> importer
    std::map<std::string, AssetRecord> records; // relative path -> record
    mutable std::mutex mutex;
    Stats stats;

    const Importer& importerFor(const std::string& path) const {
        static const Importer passThrough{"passthrough", 1, importPassThrough};
        const auto it = importers.find(lower(fs::path(path).extension().string()));
        return it != importers.end() ? it->second : passThrough;
    }
    fs::path metaPath(const std::string& rel) const { return root / (rel + kMetaExt); }
    void writeMeta(const AssetRecord& r) const {
        io::Json j;
        j.type = io::Json::Type::Object;
        io::Json id;
        id.type = io::Json::Type::String;
        id.str = r.id.str();
        j.obj["id"] = id;
        io::Json st;
        st.type = io::Json::Type::Object;
        for (const auto& kv : r.settings) {
            io::Json v;
            v.type = io::Json::Type::String;
            v.str = kv.second;
            st.obj[kv.first] = v;
        }
        j.obj["settings"] = st;
        const std::string text = io::writeJson(j);
        writeFile(metaPath(r.path), reinterpret_cast<const unsigned char*>(text.data()), text.size());
    }
    bool readMeta(const std::string& rel, AssetId& id, ImportSettings& settings) const {
        std::vector<unsigned char> bytes;
        if (!readFile(metaPath(rel), bytes)) return false;
        io::Json j;
        if (!io::parseJson(std::string(bytes.begin(), bytes.end()), j)) return false;
        id = AssetId::parse(j.at("id").asString());
        settings.clear();
        const io::Json& st = j.at("settings");
        for (const auto& kv : st.obj) settings[kv.first] = kv.second.asString();
        return id.valid();
    }
    // hash of a dependency's current content (tracked record when fresh, else read it)
    std::uint64_t depHash(const std::string& rel) const {
        const auto it = records.find(rel);
        if (it != records.end()) return it->second.contentHash;
        std::vector<unsigned char> b;
        if (!readFile(root / rel, b)) return 0;
        return fnv1a(b.data(), b.size());
    }
    std::uint64_t derivedKey(const AssetRecord& r, const std::vector<std::string>& deps) const {
        const Importer& imp = importerFor(r.path);
        std::uint64_t h = fnv1a(imp.name + "#" + std::to_string(imp.version));
        h = fnv1a(hex64(r.contentHash), h);
        for (const auto& kv : r.settings) h = fnv1a(kv.first + "=" + kv.second + ";", h);
        for (const std::string& d : deps) h = fnv1a(d + ":" + hex64(depHash(d)) + ";", h);
        return h == 0 ? 1 : h; // 0 means "not imported"
    }
    fs::path derived(std::uint64_t key) const { return cache / "derived" / (hex64(key) + ".bin"); }
};

AssetDatabase::AssetDatabase() : impl_(std::make_unique<Impl>()) {}
AssetDatabase::~AssetDatabase() = default;

bool AssetDatabase::open(const std::string& root, const std::string& cacheDir, std::string* err) {
    std::lock_guard<std::mutex> l(impl_->mutex);
    std::error_code ec;
    if (!fs::is_directory(root, ec)) {
        if (err) *err = "asset root is not a directory: " + root;
        return false;
    }
    fs::create_directories(fs::path(cacheDir) / "derived", ec);
    if (ec) {
        if (err) *err = "cannot create cache dir " + cacheDir + ": " + ec.message();
        return false;
    }
    impl_->root = fs::absolute(root);
    impl_->cache = fs::absolute(cacheDir);
    impl_->records.clear();
    for (const char* e : {".glsl", ".vert", ".frag", ".geom", ".comp"}) impl_->importers[e] = {"shader", 1, importShader};
    impl_->importers[".gltf"] = {"gltf", 3, importGltf}; // v2: packed geometry (B4b); v3: + extras trailer (B4e)
    impl_->importers[".glb"] = {"gltf", 3, importGltf};
    for (const char* e : {".png", ".jpg", ".jpeg"}) impl_->importers[e] = {"texture", 1, importTexture}; // B4c
    // index of a previous session
    std::vector<unsigned char> bytes;
    io::Json idx;
    if (readFile(impl_->cache / "assetdb.json", bytes) && io::parseJson(std::string(bytes.begin(), bytes.end()), idx)) {
        const io::Json& arr = idx.at("assets");
        for (std::size_t i = 0; i < arr.size(); ++i) {
            const io::Json& a = arr[i];
            AssetRecord r;
            r.id = AssetId::parse(a.at("id").asString());
            r.path = a.at("path").asString();
            r.type = assetTypeFromPath(r.path);
            r.contentHash = parseHex64(a.at("hash").asString());
            r.size = parseHex64(a.at("size").asString());
            r.mtime = static_cast<long long>(parseHex64(a.at("mtime").asString()));
            r.derivedKey = parseHex64(a.at("derived").asString());
            r.error = a.at("error").asString();
            for (const auto& kv : a.at("settings").obj) r.settings[kv.first] = kv.second.asString();
            const io::Json& deps = a.at("deps");
            for (std::size_t k = 0; k < deps.size(); ++k) r.dependencies.push_back(deps[k].asString());
            if (r.id.valid() && !r.path.empty()) impl_->records[r.path] = std::move(r);
        }
    }
    impl_->open = true;
    return true;
}

bool AssetDatabase::isOpen() const { std::lock_guard<std::mutex> l(impl_->mutex); return impl_->open; }

void AssetDatabase::registerImporter(const std::string& extension, Importer importer) {
    std::lock_guard<std::mutex> l(impl_->mutex);
    impl_->importers[lower(extension)] = std::move(importer);
}

ScanResult AssetDatabase::scan() {
    std::lock_guard<std::mutex> l(impl_->mutex);
    Impl& im = *impl_;
    ScanResult res;
    im.stats.hashed = 0;
    if (!im.open) return res;
    // phase 1: collect files + their sidecars
    struct Entry {
        std::string rel;
        fs::path path;
        std::uint64_t size = 0;
        long long mtime = 0;
        bool hasMeta = false;
        AssetId id;
        ImportSettings settings;
    };
    std::vector<Entry> entries;
    std::set<std::string> seen;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(im.root, ec); !ec && it != fs::recursive_directory_iterator();
         it.increment(ec)) {
        const fs::path& p = it->path();
        const std::string name = p.filename().string();
        if (it->is_directory(ec)) {
            if ((!name.empty() && name[0] == '.') || fs::equivalent(p, im.cache, ec)) it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(ec) || (!name.empty() && name[0] == '.')) continue;
        if (p.extension() == kMetaExt || p.extension() == ".tmp") continue;
        Entry e;
        e.rel = fs::relative(p, im.root, ec).generic_string();
        if (ec || e.rel.empty()) continue;
        e.path = p;
        e.size = static_cast<std::uint64_t>(fs::file_size(p, ec));
        e.mtime = mtimeOf(p);
        e.hasMeta = im.readMeta(e.rel, e.id, e.settings);
        if (!e.hasMeta) { // no sidecar: keep the id a known record had (sidecar deleted)
            const auto rit = im.records.find(e.rel);
            if (rit != im.records.end()) e.id = rit->second.id;
        }
        seen.insert(e.rel);
        entries.push_back(std::move(e));
    }
    std::sort(entries.begin(), entries.end(), [](const Entry& x, const Entry& y) { return x.rel < y.rel; });
    // phase 2: duplicate ids (file copied together with its sidecar) — the path that already
    // owned the id keeps it, else the lexicographically first one; the others get fresh ids
    std::map<AssetId, std::string> owner;
    for (const auto& kv : im.records)
        if (kv.second.id.valid()) owner[kv.second.id] = kv.first;
    std::map<AssetId, std::vector<Entry*>> byId;
    for (Entry& e : entries)
        if (e.id.valid()) byId[e.id].push_back(&e);
    std::set<std::string> metaDirty;
    for (auto& kv : byId) {
        if (kv.second.size() < 2) continue;
        const auto o = owner.find(kv.first);
        Entry* keep = kv.second.front();
        if (o != owner.end())
            for (Entry* e : kv.second)
                if (e->rel == o->second) keep = e;
        for (Entry* e : kv.second)
            if (e != keep) {
                e->id = AssetId();
                metaDirty.insert(e->rel);
            }
    }
    // phase 3: records
    for (Entry& e : entries) {
        auto rit = im.records.find(e.rel);
        const bool known = rit != im.records.end();
        AssetRecord& r = im.records[e.rel];
        if (!known) {
            r.path = e.rel;
            r.type = assetTypeFromPath(e.rel);
        }
        if (!e.id.valid()) {
            e.id = AssetId::generate();
            metaDirty.insert(e.rel);
        }
        if (!e.hasMeta) metaDirty.insert(e.rel);
        r.id = e.id;
        if (e.hasMeta) r.settings = e.settings;
        if (metaDirty.count(e.rel)) im.writeMeta(r);
        if (known && r.size == e.size && r.mtime == e.mtime && r.contentHash != 0) {
            res.unchanged.push_back(e.rel);
            continue;
        }
        std::vector<unsigned char> bytes;
        readFile(e.path, bytes);
        ++im.stats.hashed;
        const std::uint64_t h = fnv1a(bytes.data(), bytes.size());
        r.size = e.size;
        r.mtime = e.mtime;
        if (!known) res.added.push_back(e.rel);
        else if (h != r.contentHash) res.modified.push_back(e.rel);
        else res.unchanged.push_back(e.rel); // touched, same content
        r.contentHash = h;
    }
    for (auto it = im.records.begin(); it != im.records.end();) {
        if (!seen.count(it->first)) {
            res.removed.push_back(it->first);
            it = im.records.erase(it);
        } else {
            ++it;
        }
    }
    return res;
}

ImportResult AssetDatabase::importChanged() {
    ImportResult res;
    {
        std::lock_guard<std::mutex> l(impl_->mutex);
        Impl& im = *impl_;
        if (!im.open) return res;
        for (auto& kv : im.records) {
            AssetRecord& r = kv.second;
            // up to date: same derived key for the current inputs and the data is present
            if (r.derivedKey != 0 && r.error.empty() && r.derivedKey == im.derivedKey(r, r.dependencies) &&
                fs::exists(im.derived(r.derivedKey))) {
                res.upToDate.push_back(r.path);
                continue;
            }
            ImportContext ctx;
            ctx.root = im.root.string();
            ctx.path = r.path;
            ctx.settings = &r.settings;
            const Importer& imp = im.importerFor(r.path);
            ++im.stats.imports;
            const bool ok = readFile(im.root / r.path, ctx.source) && imp.import && imp.import(ctx);
            r.dependencies = ctx.dependencies;
            if (!ok) {
                r.error = ctx.error.empty() ? "import failed" : ctx.error;
                r.derivedKey = 0;
                res.failed.push_back(r.path);
                continue;
            }
            r.error.clear();
            r.derivedKey = im.derivedKey(r, r.dependencies);
            const fs::path out = im.derived(r.derivedKey);
            if (fs::exists(out)) ++im.stats.cacheHits;
            else if (!writeFile(out, ctx.derived.data(), ctx.derived.size())) {
                r.error = "cannot write derived data";
                r.derivedKey = 0;
                res.failed.push_back(r.path);
                continue;
            }
            res.imported.push_back(r.path);
        }
    }
    saveIndex();
    return res;
}

bool AssetDatabase::find(const AssetId& id, AssetRecord& out) const {
    std::lock_guard<std::mutex> l(impl_->mutex);
    for (const auto& kv : impl_->records)
        if (kv.second.id == id) {
            out = kv.second;
            return true;
        }
    return false;
}

bool AssetDatabase::findByPath(const std::string& path, AssetRecord& out) const {
    std::lock_guard<std::mutex> l(impl_->mutex);
    const auto it = impl_->records.find(normalizeRel(path));
    if (it == impl_->records.end()) return false;
    out = it->second;
    return true;
}

std::vector<AssetRecord> AssetDatabase::records() const {
    std::lock_guard<std::mutex> l(impl_->mutex);
    std::vector<AssetRecord> out;
    for (const auto& kv : impl_->records) out.push_back(kv.second);
    return out;
}

std::vector<std::string> AssetDatabase::dependents(const std::string& path) const {
    std::lock_guard<std::mutex> l(impl_->mutex);
    const std::string rel = normalizeRel(path);
    std::vector<std::string> out;
    for (const auto& kv : impl_->records)
        if (std::find(kv.second.dependencies.begin(), kv.second.dependencies.end(), rel) != kv.second.dependencies.end())
            out.push_back(kv.first);
    return out;
}

bool AssetDatabase::setImportSettings(const std::string& path, const ImportSettings& settings) {
    std::lock_guard<std::mutex> l(impl_->mutex);
    const auto it = impl_->records.find(normalizeRel(path));
    if (it == impl_->records.end()) return false;
    it->second.settings = settings;
    impl_->writeMeta(it->second);
    return true;
}

bool AssetDatabase::load(const AssetId& id, std::vector<unsigned char>& out) const {
    std::uint64_t key = 0;
    {
        std::lock_guard<std::mutex> l(impl_->mutex);
        for (const auto& kv : impl_->records)
            if (kv.second.id == id) key = kv.second.derivedKey;
    }
    return key != 0 && readFile(impl_->derived(key), out);
}

bool AssetDatabase::readSource(const std::string& path, std::string& out) const {
    fs::path root;
    {
        std::lock_guard<std::mutex> l(impl_->mutex);
        if (!impl_->open) return false;
        root = impl_->root;
    }
    std::vector<unsigned char> bytes;
    if (!readFile(root / normalizeRel(path), bytes)) return false;
    out.assign(bytes.begin(), bytes.end());
    return true;
}

std::future<std::vector<unsigned char>> AssetDatabase::loadAsync(const AssetId& id) const {
    if (!threadsAvailable()) { // WG2a: no threads (browser without pthreads): an already ready future
        std::promise<std::vector<unsigned char>> done;
        std::vector<unsigned char> out;
        load(id, out);
        done.set_value(std::move(out));
        return done.get_future();
    }
    return std::async(std::launch::async, [this, id]() {
        std::vector<unsigned char> out;
        load(id, out);
        return out;
    });
}

bool AssetDatabase::saveIndex(std::string* err) const {
    std::lock_guard<std::mutex> l(impl_->mutex);
    const Impl& im = *impl_;
    if (!im.open) return false;
    auto jstr = [](const std::string& v) {
        io::Json j;
        j.type = io::Json::Type::String;
        j.str = v;
        return j;
    };
    io::Json root;
    root.type = io::Json::Type::Object;
    io::Json version;
    version.type = io::Json::Type::Number;
    version.number = 1;
    root.obj["version"] = version;
    io::Json arr;
    arr.type = io::Json::Type::Array;
    for (const auto& kv : im.records) {
        const AssetRecord& r = kv.second;
        io::Json a;
        a.type = io::Json::Type::Object;
        a.obj["id"] = jstr(r.id.str());
        a.obj["path"] = jstr(r.path);
        a.obj["type"] = jstr(assetTypeName(r.type));
        a.obj["hash"] = jstr(hex64(r.contentHash));
        a.obj["size"] = jstr(hex64(r.size));
        a.obj["mtime"] = jstr(hex64(static_cast<std::uint64_t>(r.mtime)));
        a.obj["derived"] = jstr(hex64(r.derivedKey));
        a.obj["error"] = jstr(r.error);
        io::Json st;
        st.type = io::Json::Type::Object;
        for (const auto& s : r.settings) st.obj[s.first] = jstr(s.second);
        a.obj["settings"] = st;
        io::Json deps;
        deps.type = io::Json::Type::Array;
        for (const std::string& d : r.dependencies) deps.arr.push_back(jstr(d));
        a.obj["deps"] = deps;
        arr.arr.push_back(std::move(a));
    }
    root.obj["assets"] = arr;
    const std::string text = io::writeJson(root);
    if (!writeFile(im.cache / "assetdb.json", reinterpret_cast<const unsigned char*>(text.data()), text.size())) {
        if (err) *err = "cannot write " + (im.cache / "assetdb.json").string();
        return false;
    }
    return true;
}

std::string AssetDatabase::indexPath() const { return (impl_->cache / "assetdb.json").string(); }
std::string AssetDatabase::derivedPath(std::uint64_t derivedKey) const { return impl_->derived(derivedKey).string(); }
AssetDatabase::Stats AssetDatabase::stats() const { std::lock_guard<std::mutex> l(impl_->mutex); return impl_->stats; }

} // namespace fuhglgraphics::assets
