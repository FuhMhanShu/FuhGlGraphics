// PA-1/PA-2 actual GL 3.1 forward-render preview and readback smoke.
// Run without --out for CI; --out writes the selected mode as an engine PNG.
#include <fuhglgraphics/procedural/game_assets.hpp>
#include <fuhgl/fuhgl.hpp>
#include <fuhgl/render.hpp>
#include "../screenshot/png_writer.hpp"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <cmath>
#include <cstdio>
#include <deque>
#include <string>
#include <string_view>

namespace pg=fuhglgraphics::procedural;
using namespace fuhgl::math;
using fuhgl::render::MeshData;

int main(int argc,char** argv) {
    std::string mode="dungeon",output;
    pg::DungeonParams params;params.roomCount=10;
    for(int i=1;i<argc;++i) {
        const std::string_view arg=argv[i];
        if(arg=="--mode"&&i+1<argc)mode=argv[++i];
        else if(arg=="--out"&&i+1<argc)output=argv[++i];
        else if(arg=="--era"&&i+1<argc) { if(!pg::eraFromName(argv[++i],params.era))return 2; }
        else if(arg=="--seed"&&i+1<argc) {
            const std::string_view value=argv[++i];
            const auto result=std::from_chars(value.data(),value.data()+value.size(),params.seed);
            if(result.ec!=std::errc{}||result.ptr!=value.data()+value.size())return 2;
        } else {
            std::fprintf(stderr,"Usage: game_assets_screenshot [--mode dungeon|props] [--seed N] [--era antique|medieval|modern] [--out file.png]\n");return 2;
        }
    }
    if(mode!="dungeon"&&mode!="props")return 2;
#ifndef _WIN32
    if(!std::getenv("FUHGL_BACKEND"))setenv("FUHGL_BACKEND","surfaceless",0);
#else
    if(!std::getenv("FUHGL_BACKEND"))_putenv_s("FUHGL_BACKEND","surfaceless");
#endif
    constexpr int width=960,height=720;
    fuhgl::Window window;
    if(!window.create("Game assets preview",width,height))return 77;
    fuhgl::render::ForwardRenderer renderer;
    if(!renderer.create(width,height))return 1;
    renderer.setClearColor({.08f,.10f,.13f});
    renderer.setAmbient({.32f,.32f,.33f});
    renderer.addLight(fuhgl::render::Light::directional({-.4f,-1.f,-.5f},{1.f,.94f,.82f},1.6f));

    // The deque owns uploaded meshes until every draw item is finished.
    std::deque<fuhgl::render::Mesh> meshes;
    std::vector<fuhgl::render::DrawItem> draws;
    auto add=[&](const MeshData& data,Vec3 offset={}) {
        if(data.vertices.empty())return;
        meshes.emplace_back();auto& mesh=meshes.back();mesh.setMeshData(data);
        draws.push_back({&mesh,nullptr,translate(offset)});
    };
    fuhgl::IsometricCamera camera;
    camera.distance=100;camera.nearPlane=.1f;camera.farPlane=250;camera.pitch=.95f;
    if(mode=="dungeon") {
        pg::DungeonData dungeon;
        if(!pg::generateDungeon(params,dungeon))return 1;
        add(dungeon.floors);add(dungeon.walls);
        // Colored entrance/exit markers are preview-only; sockets remain
        // neutral data in the asset. Decorate room corners, not the portals.
        add(fuhgl::render::shapes::boxData({.55f,.08f,.55f},{.16f,.85f,.37f}),dungeon.rooms[dungeon.entrance].center+Vec3{0,.08f,0});
        add(fuhgl::render::shapes::boxData({.55f,.08f,.55f},{.92f,.34f,.15f}),dungeon.rooms[dungeon.exit].center+Vec3{0,.08f,0});
        for(const auto& room:dungeon.rooms) {
            pg::EraPropParams prop;prop.era=params.era;prop.seed=params.seed+room.id;
            prop.kind=pg::EraPropKind::Column;
            pg::EraPropData column;if(!pg::generateEraProp(prop,column))return 1;
            for(float x:{-2.7f,2.7f})for(float z:{-2.7f,2.7f})add(column.mesh,room.center+Vec3{x,0,z});
            prop.kind=pg::EraPropKind::Container;pg::EraPropData chest;
            if(!pg::generateEraProp(prop,chest))return 1;
            add(chest.mesh,room.center+Vec3{2.6f,0,-1.7f});
        }
        camera.target=(dungeon.bounds.minimum+dungeon.bounds.maximum)*.5f;
        const Vec3 extent=dungeon.bounds.maximum-dungeon.bounds.minimum;
        // Fit the projected bounding box with a ten-percent breathing margin.
        const auto halfProjection=[&](Vec3 axis) {
            return .5f*(std::abs(axis.x)*extent.x+std::abs(axis.y)*extent.y+std::abs(axis.z)*extent.z);
        };
        camera.baseScale=1.1f*std::max(halfProjection(camera.up()),
                                      halfProjection(camera.right())*height/width);
        std::printf("Dungeon: %zu rooms, %zu connections, hash %llx\n",dungeon.rooms.size(),dungeon.portals.size(),static_cast<unsigned long long>(dungeon.topologyHash));
    } else {
        const pg::Era eras[]={pg::Era::Antique,pg::Era::Medieval,pg::Era::Modern};
        const pg::EraPropKind kinds[]={pg::EraPropKind::Table,pg::EraPropKind::Container,pg::EraPropKind::Light,pg::EraPropKind::Column};
        camera.yaw=.20f;camera.pitch=.78f;camera.baseScale=6.9f;camera.target={0,1.3f,0};
        for(int row=0;row<3;++row)for(int col=0;col<4;++col) {
            pg::EraPropParams p;p.era=eras[row];p.kind=kinds[col];p.seed=params.seed;
            pg::EraPropData prop;if(!pg::generateEraProp(p,prop))return 1;
            const Vec3 center{(col-1.5f)*3.f,0,(row-1.f)*4.f};
            add(fuhgl::render::shapes::boxData({1.22f,.12f,1.45f},{.21f,.23f,.25f}),center+Vec3{0,-.12f,0});
            add(prop.mesh,center);
        }
    }
    renderer.render(camera,draws,width,height);
    auto* framebuffer=renderer.target();
    if(!framebuffer)return 1;
    framebuffer->bind();
    std::vector<float> depth(static_cast<std::size_t>(width)*height,1.f);
    fuhgl::gl::readPixels(0,0,width,height,fuhgl::gl::GL_DEPTH_COMPONENT,fuhgl::gl::GL_FLOAT,depth.data());
    const auto visible=std::count_if(depth.begin(),depth.end(),[](float v){return v>=0.f&&v<.999f;});
    std::printf("Generated %s: %zu visible depth pixels\n",mode.c_str(),static_cast<std::size_t>(visible));
    if(visible<width*height/100)return 1;
    if(!output.empty()) {
        std::vector<unsigned char> rgba(static_cast<std::size_t>(width)*height*4);
        fuhgl::gl::readPixels(0,0,width,height,fuhgl::gl::GL_RGBA,fuhgl::gl::GL_UNSIGNED_BYTE,rgba.data());
        if(!fuhglgraphics::screenshot::writePng(output.c_str(),rgba.data(),width,height))return 1;
    }
    return 0;
}
