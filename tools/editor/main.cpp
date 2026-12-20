// fuhglgraphics_editor - Editor 2.0 (Qt-free): window + G41 UI + G3 renderer on the editor core.
//
// Usage: fuhglgraphics_editor [project.fasset] [--width W] [--height H]
//        fuhglgraphics_editor --screenshot out.png [project.fasset] [--frames N] [--width W] [--height H]
//        [--lang en|de] [--select node/path] [--console "<tool> {json}"]... [--tab N]
//        --console runs console lines (the same tool calls an AI client makes over MCP) before the screenshot and
//        echoes the console output on stdout; --tab shows a right-hand tab (0 Inspector, 1 World, 2 Assets, ... 5 Console).
//        (the screenshot mode renders headless - surfaceless EGL - and exits 2 without a GL context)

#include "editor_app.hpp"
#include "world_panels.hpp"

#include <fuhglgraphics/procedural/worldgen.hpp>

#include <fuhglgraphics/ui/i18n.hpp>
#include <fuhglgraphics/ui/text_area.hpp>

#include <fuhgl/fuhgl.hpp>

#include "../../examples/screenshot/png_writer.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

struct Args {
    std::string project, screenshot, select, lang;
    std::vector<std::string> console;
    int tab = -1, worldTab = -1;
    std::string focus; ///< "bridge" | "road": aim the camera at the first bridge / road of the newest generated world
    float orbit[4] = {0.f, 0.f, 0.f, 0.f}; ///< --orbit dist,yawDeg,pitchDeg (applied after --focus; dist 0 = off)
    double simSeconds = -1.0; ///< start the live simulation, set three fires, run this many simulated seconds
    int width = 1600, height = 900, frames = 8;
};

Args parseArgs(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) a.screenshot = argv[++i];
        else if (std::strcmp(argv[i], "--lang") == 0 && i + 1 < argc) a.lang = argv[++i];
        else if (std::strcmp(argv[i], "--select") == 0 && i + 1 < argc) a.select = argv[++i];
        else if (std::strcmp(argv[i], "--console") == 0 && i + 1 < argc) a.console.push_back(argv[++i]);
        else if (std::strcmp(argv[i], "--tab") == 0 && i + 1 < argc) a.tab = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--world-tab") == 0 && i + 1 < argc) a.worldTab = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--sim-seconds") == 0 && i + 1 < argc) a.simSeconds = std::atof(argv[++i]);
        else if (std::strcmp(argv[i], "--focus") == 0 && i + 1 < argc) a.focus = argv[++i];
        else if (std::strcmp(argv[i], "--orbit") == 0 && i + 1 < argc)
            std::sscanf(argv[++i], "%f,%f,%f", &a.orbit[0], &a.orbit[1], &a.orbit[2]);
        else if (std::strcmp(argv[i], "--width") == 0 && i + 1 < argc) a.width = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--height") == 0 && i + 1 < argc) a.height = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) a.frames = std::atoi(argv[++i]);
        else if (argv[i][0] != '-') a.project = argv[i];
    }
    return a;
}

} // namespace

int main(int argc, char** argv) {
    using namespace fuhglgraphics;
    const Args args = parseArgs(argc, argv);
    const bool headless = !args.screenshot.empty();
    if (headless) {
#ifndef _WIN32
        if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
        if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    }

    fuhgl::Window window;
    fuhgl::WindowHints hints;
    if (!window.create("FuhGlGraphics Editor", headless ? 64 : args.width, headless ? 64 : args.height, hints)) {
        std::fprintf(stderr, "editor: no GL context / window\n");
        return 2;
    }
    if (!fuhgl::gl::version().atLeast(3, 3)) {
        std::fprintf(stderr, "editor: context below GL 3.3\n");
        return 2;
    }

    editor::EditorApp app;
    if (!args.lang.empty()) {
        fuhglgraphics::ui::Language l;
        if (!fuhglgraphics::ui::parseLanguage(args.lang, l)) {
            std::fprintf(stderr, "editor: unknown --lang '%s' (en|de)\n", args.lang.c_str());
            return 2;
        }
        fuhglgraphics::ui::setLanguage(l);
    }
    if (!app.init(args.width, args.height, headless ? nullptr : &window)) return 1;
#ifdef FUHGL_WINDOW_DROP_F53
    window.setDropCallback([&app](const std::vector<std::string>& paths) { app.dropFiles(paths); });
#endif
    if (!app.openStartup(args.project)) {
        if (headless) return 1; // interactive mode keeps running with the error in the log
    }

    if (headless) {
        if (!args.select.empty()) app.selectNode(args.select);
        for (const std::string& line : args.console) app.runCommand(line);
        if (!args.console.empty()) std::printf("%s\n", app.consoleOutput().text.get().c_str());
        if (args.simSeconds >= 0.0) {
            editor::WorldPanels& wp = app.worldPanels();
            if (wp.simStart()) {
                for (int i = 0; i < 3; ++i) wp.simIgnite();
                const float dtStep = app.document().simulation().params().fixedDt;
                wp.simStep(std::max(1, static_cast<int>(args.simSeconds / dtStep)));
                app.viewport().frame({0.f, 5.f, 0.f}, 70.f); // look at the world instead of the demo cube
            }
        }
        if (!args.focus.empty()) {
            const auto w = app.document().world("world");
            const fuhgl::render::MeshData* md = w ? (args.focus == "bridge" ? &w->bridges : &w->roads) : nullptr;
            if (md && md->vertexCount() > 0) {
                const float* v = md->vertices.data(); // first vertex: position xyz
                app.viewport().frame({v[0], v[1], v[2]}, 6.f);
                std::fprintf(stderr, "editor: focus %s at %.1f %.1f %.1f\n", args.focus.c_str(), v[0], v[1], v[2]);
            } else {
                std::fprintf(stderr, "editor: --focus %s: nothing to focus on (world %s, bridges %zu, roads %zu vertices)\n",
                             args.focus.c_str(), w ? "found" : "missing", w ? w->bridges.vertexCount() : 0u, w ? w->roads.vertexCount() : 0u);
            }
        }
        if (args.orbit[0] > 0.f) {
            app.viewport().orbit.distance = args.orbit[0];
            app.viewport().orbit.yaw = args.orbit[1] * 3.14159265f / 180.f;
            app.viewport().orbit.pitch = args.orbit[2] * 3.14159265f / 180.f;
        }
        if (args.tab >= 0) app.showRightTab(args.tab);
        if (args.worldTab >= 0) app.worldPanels().showTab(args.worldTab);
        for (int i = 0; i < args.frames; ++i) app.frame(1.f / 60.f);
        app.renderer().output().bind();
        std::vector<unsigned char> pixels(static_cast<std::size_t>(args.width) * static_cast<std::size_t>(args.height) * 4, 0);
        fuhgl::gl::readPixels(0, 0, args.width, args.height, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, pixels.data());
        if (!screenshot::writePng(args.screenshot.c_str(), pixels.data(), args.width, args.height)) {
            std::fprintf(stderr, "editor: failed to write %s\n", args.screenshot.c_str());
            return 1;
        }
        std::fprintf(stderr, "editor: wrote %s (%dx%d, %d frames, GL %d.%d)\n", args.screenshot.c_str(), args.width,
                     args.height, args.frames, fuhgl::gl::version().major, fuhgl::gl::version().minor);
        return 0;
    }

    auto last = std::chrono::steady_clock::now();
    while (!window.shouldClose() && !app.shouldQuit()) {
        window.pollEvents();
        const auto now = std::chrono::steady_clock::now();
        const float dt = std::min(0.1f, std::chrono::duration<float>(now - last).count());
        last = now;
        app.frame(dt);
        app.present();
        window.swapBuffers();
    }
    return 0;
}
