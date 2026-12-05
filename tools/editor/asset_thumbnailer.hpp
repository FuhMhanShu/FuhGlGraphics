#pragma once
// Asset thumbnails for the editor's file browser: images are decoded and scaled, glTF/GLB and
// .fasset files are rendered with a small private DeferredRenderer. Results are cached per path.

#include <fuhgl/gl/texture.hpp>

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace fuhglgraphics::render {
class DeferredRenderer;
}

namespace fuhglgraphics::editor {

class EditorDocument;

class AssetThumbnailer {
public:
    static constexpr int kSize = 128;

    AssetThumbnailer();
    ~AssetThumbnailer();
    AssetThumbnailer(const AssetThumbnailer&) = delete;
    AssetThumbnailer& operator=(const AssetThumbnailer&) = delete;

    /// @brief Thumbnail for `path` (png/jpg, glb/gltf, fasset), nullptr when the type is not
    /// supported or the file cannot be loaded. Needs a current GL context. Cached.
    const fuhgl::Texture* get(const std::string& path);
    /// @brief True when `path` has an extension thumbnails exist for.
    static bool supported(const std::string& path);
    std::size_t cacheSize() const { return cache_.size(); }
    void clear() { cache_.clear(); }

private:
    bool makeImage(const std::string& path, std::vector<unsigned char>& rgba);
    bool makeModel(const std::string& path, std::vector<unsigned char>& rgba);

    std::unique_ptr<render::DeferredRenderer> renderer_;
    std::unique_ptr<EditorDocument> doc_;
    bool rendererFailed_ = false;
    std::map<std::string, std::unique_ptr<fuhgl::Texture>> cache_; ///< null entry = failed
};

} // namespace fuhglgraphics::editor
