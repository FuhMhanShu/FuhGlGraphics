// Unit tests for the Milestone B1 shader library (pure CPU parts: virtual sources, disk
// overrides, export, #include preprocessing with line origins, defines, compiler-log mapping).

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/assets/asset_database.hpp>
#include <fuhglgraphics/shader/embedded_shaders.hpp>
#include <fuhglgraphics/shader/shader_library.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>

using namespace fuhglgraphics::shader;
namespace fs = std::filesystem;

void runShaderLibraryTests() {
    ShaderLibrary lib;
    lib.addSource("common/math.glsl", "#pragma once\nfloat sq(float x) { return x * x; }\n");
    lib.addSource("fx/util.glsl", "#include \"../common/math.glsl\"\nfloat twice(float x) { return 2.0 * sq(x); }\n");
    lib.addSource("fx/blur.frag",
                  "#version 330 core\n#include \"util.glsl\"\n#include \"common/math.glsl\"\nout vec4 c;\n"
                  "void main() { c = vec4(twice(BLUR)); }\n");
    lib.addSource("a.glsl", "#include \"b.glsl\"\n");
    lib.addSource("b.glsl", "#include \"a.glsl\"\n");
    CHECK(lib.hasSource("fx/blur.frag") && lib.hasSource("./fx/../fx/blur.frag")); // names normalized
    CHECK(!lib.hasSource("nope.glsl"));
    CHECK(lib.sourceNames().size() == 5);

    // --- preprocess: relative include, ../, root fallback, #pragma once, defines ---
    PreprocessResult pp = lib.preprocess(lib.source("fx/blur.frag"), "fx/blur.frag", {{"BLUR", "3.0"}, {"FAST", ""}});
    CHECK(pp.ok);
    CHECK(pp.text.rfind("#version 330 core\n#define BLUR 3.0\n#define FAST\n", 0) == 0);
    CHECK(pp.text.find("float sq(") != std::string::npos);
    CHECK(pp.text.find("float sq(") == pp.text.rfind("float sq(")); // once
    CHECK(pp.text.find("#include") == std::string::npos && pp.text.find("#pragma once") == std::string::npos);
    CHECK(pp.files.size() == 3 && pp.files[0] == "fx/blur.frag" && pp.files[1] == "fx/util.glsl" &&
          pp.files[2] == "common/math.glsl");
    // line origins: line 1 = #version (blur:1), 2/3 = defines, 4 = sq (math:2), 5 = twice (util:2)
    CHECK(pp.location(1) == "fx/blur.frag:1");
    CHECK(pp.location(2) == "<defines>:1");
    CHECK(pp.location(4) == "common/math.glsl:2");
    CHECK(pp.location(5) == "fx/util.glsl:2");
    CHECK(pp.location(6) == "fx/blur.frag:4");
    CHECK(pp.location(99) == "?");

    // #version from an include is hoisted to the top; further ones dropped
    lib.addSource("v/head.glsl", "#version 410 core\nin vec2 uv;\n");
    PreprocessResult pv = lib.preprocess("#include \"v/head.glsl\"\n#version 330 core\nvoid main() {}\n", "v/x.frag");
    CHECK(pv.ok && pv.text.rfind("#version 410 core\nin vec2 uv;\nvoid main() {}\n", 0) == 0);

    // errors carry file:line
    PreprocessResult missing = lib.preprocess("#version 330 core\n\n#include \"none.glsl\"\n", "m.frag");
    CHECK(!missing.ok && missing.error.find("m.frag:3") != std::string::npos &&
          missing.error.find("none.glsl") != std::string::npos);
    PreprocessResult cycle = lib.preprocess(lib.source("a.glsl"), "a.glsl");
    CHECK(!cycle.ok && cycle.error.find("cycle") != std::string::npos);
    PreprocessResult bad = lib.preprocess("#include missing-quotes\n", "q.frag");
    CHECK(!bad.ok && bad.error.find("malformed") != std::string::npos);

    // --- compiler-log mapping (Mesa, NVIDIA, generic/ANGLE formats) ---
    const std::string mesa = mapCompilerLog("0:5(12): error: `x' undeclared\n", pp);
    CHECK(mesa.find("fx/util.glsl:2:12: error: `x' undeclared") != std::string::npos);
    const std::string nv = mapCompilerLog("0(4) : error C1008: undefined variable \"y\"", pp);
    CHECK(nv.find("common/math.glsl:2: error C1008") != std::string::npos);
    const std::string gen = mapCompilerLog("ERROR: 0:6: 'z' : undeclared identifier", pp);
    CHECK(gen.find("fx/blur.frag:4: ERROR: 'z'") != std::string::npos);
    CHECK(mapCompilerLog("link failed", pp) == "link failed\n");

    // --- hash ---
    CHECK(hash64("abc") == hash64("abc") && hash64("abc") != hash64("abd"));
    CHECK(hash64("") == 1469598103934665603ull);

    // --- export + disk override ---
    const fs::path dir = fs::temp_directory_path() / "fgg_shader_lib_test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    CHECK(lib.exportSources(dir.string()) == 6);
    CHECK(fs::is_regular_file(dir / "fx" / "util.glsl"));
    lib.setSourceDirectory(dir.string());
    CHECK(lib.sourceDirectory() == dir.string());
    {
        std::ofstream(dir / "common" / "math.glsl") << "#pragma once\nfloat sq(float x) { return x * x * 1.0; }\n";
    }
    bool found = false;
    CHECK(lib.source("common/math.glsl", &found).find("x * x * 1.0") != std::string::npos && found);
    PreprocessResult po = lib.preprocess(lib.source("fx/blur.frag"), "fx/blur.frag");
    CHECK(po.ok && po.text.find("x * x * 1.0") != std::string::npos);
    // a file only on disk is a source too
    { std::ofstream(dir / "disk_only.glsl") << "float d;\n"; }
    CHECK(lib.hasSource("disk_only.glsl"));
    lib.setSourceDirectory("");
    CHECK(lib.source("common/math.glsl").find("x * x * 1.0") == std::string::npos); // embedded again
    CHECK(!lib.hasSource("disk_only.glsl"));
    fs::remove_all(dir, ec);

    // --- B4: sources through the asset database (override dir > database > embedded) ---
    {
        const fs::path proot = fs::temp_directory_path() / "fuhgl_shader_assets_test";
        std::error_code pec;
        fs::remove_all(proot, pec);
        fs::create_directories(proot / "shaders" / "common", pec);
        { std::ofstream(proot / "shaders" / "common" / "math.glsl") << "#pragma once\nfloat sq(float x) { return x * x + 7.0; }\n"; }
        { std::ofstream(proot / "shaders" / "fx" / "only_in_db.frag") << ""; } // dir missing: stream fails, fine
        fs::create_directories(proot / "shaders" / "fx", pec);
        { std::ofstream(proot / "shaders" / "fx" / "only_in_db.frag") << "#version 330 core\n#include \"common/math.glsl\"\nvoid main() {}\n"; }
        fuhglgraphics::assets::AssetDatabase db;
        std::string derr;
        CHECK(db.open(proot.string(), (proot / ".cache").string(), &derr));
        db.scan();
        db.importChanged();

        ShaderLibrary lib2;
        lib2.addSource("common/math.glsl", "#pragma once\nfloat sq(float x) { return x * x; }\n");
        CHECK(lib2.source("common/math.glsl").find("+ 7.0") == std::string::npos); // embedded before attach
        lib2.attachAssets(&db, "shaders/");
        CHECK(lib2.assets() == &db);
        bool found = false;
        CHECK(lib2.source("common/math.glsl", &found).find("+ 7.0") != std::string::npos && found); // database shadows embedded
        CHECK(lib2.hasSource("fx/only_in_db.frag"));
        const auto names = lib2.sourceNames();
        CHECK(std::find(names.begin(), names.end(), "fx/only_in_db.frag") != names.end());
        // includes resolve through the database too, with line origins preserved
        const PreprocessResult pdb = lib2.preprocess(lib2.source("fx/only_in_db.frag"), "fx/only_in_db.frag");
        CHECK(pdb.ok && pdb.text.find("+ 7.0") != std::string::npos);
        CHECK(pdb.files.size() == 2 && pdb.files[1] == "common/math.glsl");
        // an override directory still wins over the database
        const fs::path od = proot / "override";
        fs::create_directories(od / "common", pec);
        { std::ofstream(od / "common" / "math.glsl") << "float sq(float x) { return -1.0; }\n"; }
        lib2.setSourceDirectory(od.string());
        CHECK(lib2.source("common/math.glsl").find("-1.0") != std::string::npos);
        lib2.setSourceDirectory("");
        // change tracking: an edited project file is detected through the database hash
        lib2.watchSource("common/math.glsl");
        CHECK(!lib2.pollChanges());
        const std::uint64_t g0 = lib2.generation();
        { std::ofstream(proot / "shaders" / "common" / "math.glsl") << "#pragma once\nfloat sq(float x) { return x * x + 18.0; }\n"; }
        CHECK(lib2.pollChanges());
        CHECK(lib2.generation() == g0 + 1);
        CHECK(lib2.source("common/math.glsl").find("+ 18.0") != std::string::npos);
        // detach: embedded again
        lib2.attachAssets(nullptr);
        CHECK(lib2.source("common/math.glsl").find("+ 18.0") == std::string::npos);
        fs::remove_all(proot, pec);
    }

    // shaders/ files embedded at build time (cmake/EmbedShaders.cmake): sorted, unique, ASCII, #version
    {
        std::size_t n = 0;
        const EmbeddedShader* e = embeddedShaders(&n);
        CHECK(n >= 38);
        bool sorted = true, ascii = true, sizes = true, hasFire = false, hasMain = false;
        for (std::size_t i = 0; i < n; ++i) {
            const std::string name = e[i].name, text(e[i].text, e[i].size);
            if (i > 0 && !(std::string(e[i - 1].name) < name)) sorted = false;
            if (text.empty() || text.size() != e[i].size || e[i].text[e[i].size] != '\0') sizes = false;
            for (unsigned char c : text)
                if (c >= 0x80) ascii = false;
            if (name == "fx/fire.frag") hasFire = text.rfind("#version 330 core", 0) == 0;
            if (name == "deferred/lighting/main.glsl") hasMain = text.find("void main") != std::string::npos;
        }
        CHECK(sorted);
        CHECK(ascii);
        CHECK(sizes);
        CHECK(hasFire);
        CHECK(hasMain);
    }

    CHECK(std::string(stageName(Stage::Compute)) == "compute");
    CHECK(&ShaderLibrary::shared() == &ShaderLibrary::shared());
}
