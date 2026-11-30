// Compiles every character-pipeline GLSL shader with an offline reference compiler
// (glslangValidator, path in argv[1]) — no GL context needed. Usage:
//   fuhglgraphics_character_shaders <glslangValidator> <output dir>

#include <fuhglgraphics/character/character_morph.hpp>
#include <fuhglgraphics/character/character_skinning.hpp>

#include <cstdio>
#include <cstdlib>
#include <string>

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s <glslangValidator> <output dir>\n", argv[0]);
        return 2;
    }
    namespace ch = fuhglgraphics::character;
    const struct { const char* file; const char* src; } shaders[] = {
        {"character_morph.comp", ch::morphComputeShaderGlsl()},
        {"character_pose_drivers.comp", ch::poseDriverComputeShaderGlsl()},
        {"character_skin.vert", ch::skinVertexShaderGlsl()},
    };
    int failed = 0;
    for (const auto& s : shaders) {
        const std::string path = std::string(argv[2]) + "/" + s.file;
        std::FILE* f = std::fopen(path.c_str(), "w");
        if (!f) return 2;
        std::fputs(s.src, f);
        std::fclose(f);
        const std::string cmd = std::string("\"") + argv[1] + "\" \"" + path + "\"";
        const int rc = std::system(cmd.c_str());
        std::printf("%s: %s\n", s.file, rc == 0 ? "ok" : "FAILED");
        if (rc != 0) ++failed;
    }
    return failed == 0 ? 0 : 1;
}
