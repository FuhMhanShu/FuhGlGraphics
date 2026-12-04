// Compiles every character-pipeline GLSL shader with an offline reference compiler
// (glslangValidator, path in argv[1]) — no GL context needed. Usage:
//   fuhglgraphics_character_shaders <glslangValidator> <output dir>

#include <fuhglgraphics/character/character_morph.hpp>
#include <fuhglgraphics/character/character_shading.hpp>
#include <fuhglgraphics/character/character_skinning.hpp>
#include <fuhglgraphics/character/character_ssss.hpp>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s <glslangValidator> <output dir>\n", argv[0]);
        return 2;
    }
    namespace ch = fuhglgraphics::character;
    // every LOD permutation of the pixel shaders (all features, near, mid, far, none)
    const std::uint32_t perms[] = {0xFFu, ch::LodDualLobe | ch::LodPsd | ch::LodExpressions | ch::LodDqs,
                                   ch::LodDqs, 0u};
    std::vector<std::string> keep;
    struct Item { std::string file; const char* src; };
    std::vector<Item> shaders = {
        {"character_morph.comp", ch::morphComputeShaderGlsl()},
        {"character_pose_drivers.comp", ch::poseDriverComputeShaderGlsl()},
        {"character_skin.vert", ch::skinVertexShaderGlsl()},
    };
    keep.reserve(12);
    shaders.push_back({"character_fullscreen.vert", ch::fullscreenVertexShaderGlsl()});
    keep.push_back(ch::ssssFragmentShaderGlsl(17));
    shaders.push_back({"character_ssss_17.frag", keep.back().c_str()});
    keep.push_back(ch::ssssFragmentShaderGlsl(25));
    shaders.push_back({"character_ssss_25.frag", keep.back().c_str()});
    for (std::uint32_t f : perms) {
        keep.push_back(ch::skinFragmentShaderGlsl(f));
        shaders.push_back({"character_skin_" + std::to_string(f) + ".frag", keep.back().c_str()});
        keep.push_back(ch::eyeFragmentShaderGlsl(f));
        shaders.push_back({"character_eye_" + std::to_string(f) + ".frag", keep.back().c_str()});
    }
    int failed = 0;
    for (const auto& s : shaders) {
        const std::string path = std::string(argv[2]) + "/" + s.file;
        std::FILE* f = std::fopen(path.c_str(), "w");
        if (!f) return 2;
        std::fputs(s.src, f);
        std::fclose(f);
        const std::string cmd = std::string("\"") + argv[1] + "\" \"" + path + "\"";
        const int rc = std::system(cmd.c_str());
        std::printf("%s: %s\n", s.file.c_str(), rc == 0 ? "ok" : "FAILED");
        if (rc != 0) ++failed;
    }
    // link the vertex shader with every pixel shader (varying interface)
    const std::string vert = std::string(argv[2]) + "/character_skin.vert";
    for (const Item& s : shaders) {
        if (s.file.size() < 5 || s.file.compare(s.file.size() - 5, 5, ".frag") != 0) continue;
        const bool post = s.file.rfind("character_ssss", 0) == 0;
        const std::string vs = post ? std::string(argv[2]) + "/character_fullscreen.vert" : vert;
        const std::string cmd = std::string("\"") + argv[1] + "\" -l \"" + vs + "\" \"" + argv[2] + "/" + s.file + "\"";
        const int rc = std::system(cmd.c_str());
        std::printf("link %s + %s: %s\n", post ? "character_fullscreen.vert" : "character_skin.vert", s.file.c_str(),
                    rc == 0 ? "ok" : "FAILED");
        if (rc != 0) ++failed;
    }
    return failed == 0 ? 0 : 1;
}
