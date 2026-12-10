// PI-1 hardware probe. Use desktop GLSL 1.40 and an RGBA8 framebuffer so the
// test needs neither a display server nor the deferred renderer's HDR targets.
#include <fuhgl/fuhgl.hpp>
#include <array>
#include <iostream>
#include <string_view>

int main(int argc, char** argv) {
    const bool requireV3d = argc == 2 && std::string_view(argv[1]) == "--require-v3d";
    fuhgl::Window window;
    if (!window.create("Pi framebuffer probe", 64, 64)) {
        std::cerr << "No EGL / OpenGL context available\n";
        return requireV3d ? 1 : 77;
    }
    const auto device = fuhgl::gl::queryDeviceInfo();
    std::cout << device.report() << std::endl;
    if (requireV3d && device.renderer.find("V3D") == std::string::npos) {
        std::cerr << "Expected the Pi V3D renderer, obtained " << device.renderer << '\n';
        return 1;
    }

    fuhgl::Renderbuffer color;
    fuhgl::Framebuffer target;
    if (!color.create() || !target.create()) return 1;
    color.bind();
    color.storage(fuhgl::gl::GL_RGBA8, 64, 64);
    target.bind();
    target.attachRenderbuffer(fuhgl::Framebuffer::Attachment::Color0, color);
    if (!target.isComplete()) return 1;

    // Vertex ID generates a screen-filling triangle, avoiding buffer setup.
    fuhgl::Shader vertex(fuhgl::Shader::Type::Vertex), fragment(fuhgl::Shader::Type::Fragment);
    if (!vertex.compile("#version 140\nvoid main(){ vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);"
                        "gl_Position=vec4(2.0*p-1.0,0.0,1.0); }") ||
        !fragment.compile("#version 140\nout vec4 color; void main(){color=vec4(1,0,0,1);}")) {
        std::cerr << vertex.infoLog() << fragment.infoLog() << '\n';
        return 1;
    }
    fuhgl::Program program;
    program.create();
    program.attach(vertex);
    program.attach(fragment);
    if (!program.link()) {
        std::cerr << program.infoLog() << '\n';
        return 1;
    }
    fuhgl::VertexArray vertices;
    vertices.create();
    vertices.bind();
    program.use();
    fuhgl::gl::viewport(0, 0, 64, 64);
    fuhgl::gl::clearColor(0, 0, 1, 1);
    fuhgl::gl::clear(fuhgl::gl::ClearBit::Color);
    fuhgl::gl::drawArrays(fuhgl::gl::Primitive::Triangles, 0, 3);

    std::array<unsigned char, 4> pixel{};
    fuhgl::gl::readPixels(32, 32, 1, 1, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, pixel.data());
    if (pixel != std::array<unsigned char, 4>{255, 0, 0, 255}) {
        std::cerr << "Expected a red triangle at the center of the blue framebuffer\n";
        return 1;
    }
    std::cout << "RGBA8 triangle readback passed\n";
}
