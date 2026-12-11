// G32 lineup screenshot tool: the procedural creature pipeline, humans of different sex and
// age, and the zombie mode — each group standing in a row on a daylight meadow (sun + sky
// IBL, CSM shadows, SSAO). Creatures use the baked UV-free maps, humans and zombies the
// per-vertex paint. The walk shot re-meshes gait poses (creatureGaitPose -> applyPose).
// Headless (surfaceless EGL) to PNG for docs/images/.
//
// Usage: fuhglgraphics_creature_lineup --prefix g32_lineup [--width 1280] [--height 720]
//          [--frames 12] [--scale 1.0] [--res 1.0] [--glb <dir>]
//
// Writes <prefix>_{creatures,humans,faces,zombies,wounds,walk,skinned}.png; the skinned shot
// rigs the actors (bind-pose mesh + skin weights + baked walk clip, G14 GPU skinning);
// --glb additionally exports them as skinned, animated glTF binaries.
// Exit code 2 when no headless GL context is available.

#include <fuhglgraphics/graphics.hpp>

#include <fuhglgraphics/procedural/creature_rig.hpp>
#include <fuhglgraphics/procedural/hairgen.hpp>
#include <fuhglgraphics/procedural/creaturegen.hpp>
#include <fuhglgraphics/procedural/humangen.hpp>
#include <fuhglgraphics/procedural/marching_cubes.hpp>
#include <fuhglgraphics/procedural/noise.hpp>
#include <fuhglgraphics/procedural/sdf.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/render.hpp>

#include "../screenshot/png_writer.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

using fuhgl::math::Vec3;
namespace pg = fuhglgraphics::procedural;

struct Args {
    std::string prefix = "g32_lineup";
    int width = 1280, height = 720, frames = 12;
    float scale = 1.f, res = 1.f;
    std::string glbDir; ///< --glb <dir>: also write rigged, animated .glb files
    std::string only;   ///< --only <shot>: render just one shot (creatures|humans|faces|dental|zombies|walk|skinned)
};

Args parseArgs(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--prefix") == 0 && i + 1 < argc) a.prefix = argv[++i];
        else if (std::strcmp(argv[i], "--width") == 0 && i + 1 < argc) a.width = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--height") == 0 && i + 1 < argc) a.height = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) a.frames = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--scale") == 0 && i + 1 < argc) a.scale = std::atof(argv[++i]);
        else if (std::strcmp(argv[i], "--res") == 0 && i + 1 < argc) a.res = std::atof(argv[++i]);
        else if (std::strcmp(argv[i], "--glb") == 0 && i + 1 < argc) a.glbDir = argv[++i];
        else if (std::strcmp(argv[i], "--only") == 0 && i + 1 < argc) a.only = argv[++i];
    }
    return a;
}

void aimAt(fuhgl::FirstPersonCamera& cam, const Vec3& target) {
    const Vec3 d = fuhgl::math::normalize(target - cam.position);
    cam.yaw = std::atan2(d.x, -d.z);
    cam.pitch = std::asin(d.y);
}

fuhgl::Texture uploadMap(int size, const std::vector<unsigned char>& data) {
    fuhgl::Texture t(fuhgl::Texture::Target::Tex2D);
    t.bind();
    t.setImage2D(0, fuhgl::gl::GL_RGBA8, size, size, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE,
                 data.data());
    t.generateMipmap();
    t.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_LINEAR_MIPMAP_LINEAR);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_LINEAR);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_S, fuhgl::gl::GL_REPEAT);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_T, fuhgl::gl::GL_CLAMP_TO_EDGE);
    return t;
}

// clear midday sky: blue gradient + soft clouds, bright sun disc
fuhgl::Texture makeDaySky(int size, const pg::Noise& noise, const Vec3& sunDir) {
    fuhgl::Texture cube;
    if (!cube.create(fuhgl::Texture::Target::Cube)) return cube;
    cube.bind();
    const fuhgl::Texture::CubeFace order[6] = {
        fuhgl::Texture::CubeFace::PosX, fuhgl::Texture::CubeFace::NegX, fuhgl::Texture::CubeFace::PosY,
        fuhgl::Texture::CubeFace::NegY, fuhgl::Texture::CubeFace::PosZ, fuhgl::Texture::CubeFace::NegZ,
    };
    const Vec3 zenith{0.22f, 0.42f, 0.78f}, horizon{0.72f, 0.82f, 0.92f}, ground{0.32f, 0.36f, 0.24f};
    std::vector<unsigned char> px(static_cast<std::size_t>(size) * size * 4);
    for (int face = 0; face < 6; ++face) {
        for (int j = 0; j < size; ++j)
            for (int i = 0; i < size; ++i) {
                const float u = 2.f * (i + 0.5f) / size - 1.f;
                const float v = 2.f * (j + 0.5f) / size - 1.f;
                Vec3 d;
                switch (face) {
                    case 0: d = {1.f, -v, -u}; break;
                    case 1: d = {-1.f, -v, u}; break;
                    case 2: d = {u, 1.f, v}; break;
                    case 3: d = {u, -1.f, -v}; break;
                    case 4: d = {u, -v, 1.f}; break;
                    default: d = {-u, -v, -1.f}; break;
                }
                d = fuhgl::math::normalize(d);
                Vec3 col = fuhgl::math::lerp(horizon, zenith, std::pow(std::fmax(0.f, d.y), 0.6f));
                if (d.y < 0.f) col = fuhgl::math::lerp(horizon, ground, std::fmin(1.f, -d.y * 4.f));
                const float cl = noise.fbm3(d.x * 3.f, d.y * 6.f, d.z * 3.f, 4, pg::Noise::Base::Simplex);
                if (d.y > 0.f)
                    col = fuhgl::math::lerp(col, Vec3{0.95f, 0.96f, 0.98f},
                                            0.7f * fuhgl::math::smoothstep(0.15f, 0.55f, cl) *
                                                fuhgl::math::smoothstep(0.02f, 0.2f, d.y));
                col += Vec3{1.f, 0.95f, 0.8f} * (3.f * std::pow(std::fmax(0.f, fuhgl::math::dot(d, sunDir)), 400.f));
                unsigned char* p = px.data() + (static_cast<std::size_t>(j) * size + i) * 4;
                p[0] = static_cast<unsigned char>(fuhgl::math::clamp(col.x, 0.f, 1.f) * 255.f);
                p[1] = static_cast<unsigned char>(fuhgl::math::clamp(col.y, 0.f, 1.f) * 255.f);
                p[2] = static_cast<unsigned char>(fuhgl::math::clamp(col.z, 0.f, 1.f) * 255.f);
                p[3] = 255;
            }
        cube.setImageCubeFace(order[face], 0, fuhgl::gl::GL_RGBA8, size, fuhgl::gl::GL_RGBA,
                              fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
    }
    cube.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_LINEAR);
    cube.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_LINEAR);
    cube.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_S, fuhgl::gl::GL_CLAMP_TO_EDGE);
    cube.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_T, fuhgl::gl::GL_CLAMP_TO_EDGE);
    cube.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_R, fuhgl::gl::GL_CLAMP_TO_EDGE);
    return cube;
}

// one generated actor (mesh + optional baked maps) and its footprint for the row layout
struct Actor {
    std::unique_ptr<fuhgl::render::Mesh> mesh;
    std::unique_ptr<fuhgl::Texture> albedo, normal;
    float roughness = 0.6f;
    float halfWidth = 0.5f; // along the row (x after yaw)
    float height = 1.f;
    float yaw = 0.f;
    // rigged mode: bind-pose mesh deformed by linear blend skinning (G14 GPU + CPU copy)
    std::unique_ptr<fuhglgraphics::anim::GpuSkinner> skinner;
    fuhgl::render::MeshData bindMesh;
};

// rigs an actor: rest-pose mesh + skin weights + baked walk clip; the pose at `t` comes from
// the clip (no re-meshing). The CPU-skinned copy feeds shadows/fallback, the GpuSkinner the
// G-buffer pass. Optionally writes an animated, skinned .glb.
void rigActor(Actor& a, const pg::Skeleton& skel, const pg::Gait& gait,
              const fuhgl::render::MeshData& mesh, float blendK, float t, const std::string& glb,
              const pg::RigExportMaterial& mat) {
    const pg::CreatureRig rig = pg::buildRig(skel);
    const fuhglgraphics::anim::SkinWeights sw = pg::computeSkinWeights(mesh, skel, 0.35f * blendK);
    const fuhglgraphics::anim::AnimationClip clip = pg::bakeGaitClip(skel, rig, gait, 24, "walk");
    const std::vector<fuhgl::math::Mat4> pal = pg::rigPalette(rig, pg::sampleClipPose(rig, clip, t));
    fuhgl::render::MeshData skinned;
    fuhglgraphics::anim::skinMeshCpu(mesh, sw, pal, skinned);
    a.mesh->setMeshData(skinned);
    a.bindMesh = mesh;
    if (fuhglgraphics::anim::GpuSkinner::supported()) {
        a.skinner = std::make_unique<fuhglgraphics::anim::GpuSkinner>();
        if (a.skinner->create(a.bindMesh, sw)) a.skinner->uploadPalette(pal);
        else a.skinner.reset();
    }
    if (!glb.empty()) {
        std::string err;
        if (pg::exportRiggedGlb(glb, mesh, sw, rig, {clip}, mat, &err))
            std::fprintf(stderr, "creature_lineup: wrote %s (%zu joints, clip %.2f s)\n", glb.c_str(),
                         rig.jointCount(), clip.duration);
        else
            std::fprintf(stderr, "creature_lineup: glb export failed: %s\n", err.c_str());
    }
}

float extentAlong(const Vec3& mn, const Vec3& mx, float yaw) {
    // half extent of the rotated bounds along world x
    const float c = std::fabs(std::cos(yaw)), s = std::fabs(std::sin(yaw));
    return 0.5f * ((mx.x - mn.x) * c + (mx.z - mn.z) * s);
}

Actor creatureActor(const pg::Ecology& eco, unsigned seed, int res, bool zombie, float yaw,
                    float poseTime = -1.f, float skinTime = -1.f, const std::string& glb = {}) {
    pg::Blueprint bp = pg::deriveBlueprint(eco, seed);
    pg::Skeleton skel = pg::buildBlueprintSkeleton(bp);
    pg::Anatomy an = pg::deriveAnatomy(bp);
    pg::Palette pal = pg::derivePalette(eco);
    pg::Pattern pt = pg::derivePattern(eco, seed * 7u + 1u);
    pt.iterations = 500;
    pg::Gait gait = pg::deriveGait(bp);
    pg::ZombieParams zp;
    zp.seed = seed;
    zp.decay = 0.8f;
    if (zombie) {
        pg::zombifySkeleton(skel, zp);
        an = pg::zombifyAnatomy(an, skel, zp);
        pal = pg::zombifyPalette(pal, zp);
        gait = pg::zombifyGait(gait, zp);
    }
    if (poseTime >= 0.f) skel = pg::applyPose(skel, pg::creatureGaitPose(skel, gait, poseTime, {}));
    pg::SurfaceMasks surf = pg::extractSurface(skel, an, res, {1.f, 1.f, 1.f});
    const pg::BakedMaps maps = pg::bakeMaterial(skel, an, pal, pt, 256);
    Actor a;
    a.mesh = std::make_unique<fuhgl::render::Mesh>();
    a.mesh->setMeshData(surf.mesh);
    a.albedo = std::make_unique<fuhgl::Texture>(uploadMap(maps.size, maps.albedo));
    a.normal = std::make_unique<fuhgl::Texture>(uploadMap(maps.size, maps.normal));
    a.roughness = pal.roughness;
    if (skinTime >= 0.f) {
        // glTF has no baked creature texture here -> paint the albedo into the vertex colors
        pg::SurfaceMasks painted = surf;
        if (!glb.empty()) pg::paintSurface(painted, skel, an, pal, pt);
        rigActor(a, skel, gait, surf.mesh, an.skinBlendK, skinTime, {}, {});
        if (!glb.empty()) {
            Actor tmp;
            tmp.mesh = std::make_unique<fuhgl::render::Mesh>();
            pg::RigExportMaterial m;
            m.roughness = pal.roughness;
            rigActor(tmp, skel, gait, painted.mesh, an.skinBlendK, skinTime, glb, m);
        }
    }
    a.yaw = yaw;
    a.halfWidth = extentAlong(surf.bmin, surf.bmax, yaw) * 0.8f;
    a.height = surf.bmax.y;
    std::fprintf(stderr, "creature_lineup: creature %.0f kg%s -> %zu tris\n", eco.bodyMassKg,
                 zombie ? " (zombie)" : "", surf.mesh.indices.size() / 3);
    return a;
}

// tiny deterministic helper for the demo (eye color per seed)
float hash01(unsigned s) {
    s = (s ^ 61u) ^ (s >> 16);
    s *= 9u;
    s ^= s >> 4;
    s *= 0x27d4eb2du;
    s ^= s >> 15;
    return static_cast<float>(s % 1000u) / 999.f;
}

Actor humanActor(pg::Sex sex, float age, unsigned seed, float skinTone, float hairTone, int res,
                 bool zombie, float yaw, float poseTime = -1.f, float bodyFat = 0.35f,
                 float skinTime = -1.f, const std::string& glb = {}, int detail = 0, float jawAngle = 0.f) {
    pg::HumanTraits t;
    t.sex = sex;
    t.ageYears = age;
    t.skinTone = skinTone;
    t.hairTone = hairTone;
    t.eyeTone = hash01(seed);
    t.bodyFat = bodyFat;
    pg::HumanBlueprint bp = pg::deriveHumanBlueprint(t, seed);
    bp.strandHair = true;
    pg::Skeleton skel = pg::buildHumanSkeleton(bp);
    pg::Anatomy an = pg::deriveHumanAnatomy(bp);
    pg::HumanLook look = pg::deriveHumanLook(t, seed);
    pg::Gait gait = pg::deriveHumanGait(bp);
    if (zombie) {
        pg::ZombieParams zp;
        zp.seed = seed;
        zp.decay = 0.75f;
        pg::zombifySkeleton(skel, zp);
        an = pg::zombifyAnatomy(an, skel, zp);
        look = pg::zombifyLook(look, zp);
        gait = pg::zombifyGait(gait, zp);
    }
    if (jawAngle > 0.f) skel = pg::poseHumanJaw(skel, jawAngle);
    if (poseTime >= 0.f) skel = pg::applyPose(skel, pg::creatureGaitPose(skel, gait, poseTime, {}));
    const int r = static_cast<int>(res * std::sqrt(std::fmax(0.25f, bp.stature / 1.7f)));
    pg::SurfaceMasks surf;
    if (detail > 0) {
        // detail region: head + shoulders at a fine voxel size (the cut below is out of frame)
        Vec3 hc{0.f, bp.stature, 0.f};
        for (int i = 0; i < static_cast<int>(skel.nodes.size()); ++i)
            if (skel.nodes[i].name == "head") hc = skel.worldPos(i);
        const float hh = bp.headHeight;
        // detail 1: head + shoulders, 2: upper body (head to hips, arms included)
        const Vec3 lo = detail == 1 ? hc - Vec3{1.2f, 1.25f, 0.8f} * hh
                                    : Vec3{-bp.stature, bp.legLength - 0.1f * bp.stature, -bp.stature};
        const Vec3 hi = detail == 1 ? hc + Vec3{1.2f, 0.7f, 0.8f} * hh : Vec3{bp.stature, 2.f * bp.stature, bp.stature};
        surf = pg::extractSurfaceRegion(skel, an, res, lo, hi, {1.f, 1.f, 1.f});
    } else {
        surf = pg::extractSurface(skel, an, std::max(64, r), {1.f, 1.f, 1.f});
    }
    pg::paintHuman(surf, skel, bp, look, an);
    // strand hair (+ beard) appended to the body mesh: skinned with the head like the rest
    const fuhgl::render::MeshData hair = pg::generateHair(skel, bp, look, an, {}, seed);
    pg::appendMesh(surf.mesh, hair);
    Actor a;
    a.mesh = std::make_unique<fuhgl::render::Mesh>();
    a.mesh->setMeshData(surf.mesh);
    a.roughness = look.roughness;
    if (skinTime >= 0.f) {
        pg::RigExportMaterial m;
        m.roughness = look.roughness;
        rigActor(a, skel, gait, surf.mesh, an.skinBlendK, skinTime, glb, m);
    }
    a.yaw = yaw;
    a.halfWidth = std::fmax(0.18f, extentAlong(surf.bmin, surf.bmax, yaw) * 0.75f);
    a.height = surf.bmax.y;
    std::fprintf(stderr, "creature_lineup: %s %.0f y%s -> %.2f m, %zu tris\n",
                 sex == pg::Sex::Female ? "female" : "male", age, zombie ? " (zombie)" : "",
                 bp.stature, surf.mesh.indices.size() / 3);
    return a;
}

} // namespace

int main(int argc, char** argv) {
    using namespace fuhglgraphics;
    const Args args = parseArgs(argc, argv);
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    fuhgl::Window window;
    if (!window.create("fuhglgraphics_creature_lineup", 64, 64)) {
        std::fprintf(stderr, "creature_lineup: no GL context (headless without EGL?)\n");
        return 2;
    }
    if (!fuhgl::gl::version().atLeast(3, 3)) {
        std::fprintf(stderr, "creature_lineup: context below GL 3.3\n");
        return 2;
    }

    const pg::Noise noise(777u);
    const Vec3 sunDir = fuhgl::math::normalize(Vec3{0.45f, 0.75f, 0.55f});
    const int cRes = static_cast<int>(96 * args.res);
    const int hRes = static_cast<int>(200 * args.res);

    // ground: one large meadow slab with grass-tone vertex color variation
    fuhgl::render::Mesh ground;
    {
        fuhgl::render::MeshData md = pg::meshFromSdf(
            [](const Vec3& p) { return pg::sdf::box(p - Vec3{0.f, -0.5f, 0.f}, {40.f, 0.5f, 40.f}); },
            {-40.f, -1.01f, -40.f}, {40.f, 0.01f, 40.f}, 4, {0.30f, 0.40f, 0.18f});
        ground.setMeshData(md);
    }

    fuhgl::Texture skyCube = makeDaySky(128, noise, sunDir);
    fuhgl::render::Environment env;
    if (skyCube.id() != 0 && !env.createFromCubemap(skyCube, 16, 32, 64))
        std::fprintf(stderr, "creature_lineup: IBL bake failed, continuing without env\n");
    env.intensity = 0.45f;

    render::DeferredRenderer renderer;
    if (!renderer.create(args.width, args.height, 0)) return 1;
    renderer.setRenderScale(args.scale);
    renderer.enableCsmShadows(2048, 4);
    if (skyCube.id() != 0) renderer.setSkyCubemap(&skyCube);
    renderer.skyTop = {0.22f, 0.42f, 0.78f};
    renderer.skyBottom = {0.72f, 0.82f, 0.92f};

    // renders one row of actors (standing side by side along x, facing +Z) to a PNG
    const auto shootRow = [&](std::vector<Actor>& row, const std::string& path, float camDist,
                              float camHeight, float lookHeight, const Vec3* camPos = nullptr,
                              const Vec3* camTarget = nullptr,
                              std::vector<unsigned char>* pixelsOut = nullptr) {
        scene::Scene scene;
        {
            scene::MeshEntry& e = scene.root().createChild("ground").attach<scene::MeshComponent>().addMesh(&ground);
            e.albedo = {1.f, 1.f, 1.f};
            e.roughness = 0.95f;
        }
        float total = 0.f;
        for (const Actor& a : row) total += 2.f * a.halfWidth;
        const float gap = 0.25f;
        total += gap * (row.size() - 1);
        float x = -0.5f * total;
        float maxH = 0.f;
        for (std::size_t i = 0; i < row.size(); ++i) {
            Actor& a = row[i];
            x += a.halfWidth;
            scene::Node& n = scene.root().createChild("actor" + std::to_string(i));
            n.translation = {x, 0.f, 0.f};
            n.rotation = fuhgl::math::fromAxisAngle(a.yaw, {0.f, 1.f, 0.f});
            scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(a.mesh.get());
            e.albedo = {1.f, 1.f, 1.f};
            e.albedoTexture = a.albedo.get();
            e.normalMap = a.normal.get();
            if (a.skinner) {
                e.gpuSkin = a.skinner.get();
                e.meshData = &a.bindMesh;
            }
            e.roughness = a.roughness;
            e.metallic = 0.02f;
            x += a.halfWidth + gap;
            maxH = std::fmax(maxH, a.height);
        }
        scene.root().createChild("sun").attach<scene::LightComponent>().light =
            fuhgl::render::Light::directional(-sunDir, {1.0f, 0.95f, 0.86f}, 1.5f);
        scene.root().createChild("fill").attach<scene::LightComponent>().light =
            fuhgl::render::Light::directional({0.4f, -0.4f, -0.8f}, {0.55f, 0.65f, 0.85f}, 0.3f);
        fuhgl::FirstPersonCamera cam;
        cam.fovY = fuhgl::math::radians(40.f);
        scene.root().createChild("camera").attach<scene::CameraComponent>().camera = &cam;
        scene.root().effects.enable(render::Effect::Taa);
        scene.root().effects.enable(render::Effect::Tonemap);
        scene.root().effects.enable(render::Effect::Ibl);
        scene.root().effects.enable(render::Effect::CsmShadows);
        scene.root().effects.enable(render::Effect::Ssao);
        scene.root().effects.enable(render::Effect::GpuSkinning);
        scene.root().effects.params.exposure = 0.85f;
        scene.root().effects.params.taaBlend = 0.1f;
        scene.root().effects.params.shadowCenter = {0.f, 1.f, 0.f};
        scene.root().effects.params.shadowRadius = 0.6f * total + 4.f;
        scene.root().effects.params.shadowZNear = 0.5f;
        scene.root().effects.params.shadowZFar = 80.f;
        scene.root().effects.params.ssaoRadius = 0.3f;
        scene.root().effects.params.ssaoIntensity = 1.0f;
        // frame the whole row: distance from the row width and the tallest actor
        const float aspect = static_cast<float>(args.width) / args.height;
        const float halfFovX = std::atan(std::tan(0.5f * cam.fovY) * aspect);
        const float dist = std::fmax(camDist, std::fmax(0.5f * total * 1.08f / std::tan(halfFovX),
                                                        0.62f * maxH / std::tan(0.5f * cam.fovY)));
        cam.position = {0.f, camHeight * maxH, dist};
        aimAt(cam, {0.f, lookHeight * maxH, 0.f});
        if (camPos && camTarget) {
            cam.position = *camPos;
            aimAt(cam, *camTarget);
        }
        for (int f = 0; f < args.frames; ++f) {
            scene::FrameData frame;
            scene.fillFrame(frame, &cam, args.width, args.height);
            frame.effects.applyTo(renderer);
            frame.view.env = &env;
            frame.view.fogColor = {0.72f, 0.82f, 0.92f};
            frame.view.fogDensity = 0.002f;
            renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems,
                            frame.lightProbes, &frame.decals, frame.water, &frame.skins);
        }
        fuhgl::gl::flush();
        renderer.output().bind();
        std::vector<unsigned char> pixels(static_cast<std::size_t>(args.width) * args.height * 4, 0);
        fuhgl::gl::readPixels(0, 0, args.width, args.height, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE,
                              pixels.data());
        if (pixelsOut) {
            *pixelsOut = std::move(pixels);
            return true;
        }
        if (!fuhglgraphics::screenshot::writePng(path.c_str(), pixels.data(), args.width, args.height)) {
            std::fprintf(stderr, "creature_lineup: failed to write %s\n", path.c_str());
            return false;
        }
        std::fprintf(stderr, "creature_lineup: wrote %s\n", path.c_str());
        return true;
    };

    const float profile = fuhgl::math::radians(-62.f); // 3/4 profile for animals
    // --- 1. creatures: ecology -> blueprint (fixed generator) ---
    if (args.only.empty() || args.only == "creatures")
    {
        pg::Ecology herb;
        herb.bodyMassKg = 80.f;
        herb.diet = pg::Diet::Herbivore;
        herb.biome = pg::CreatureBiome::Savanna;
        pg::Ecology carn;
        carn.bodyMassKg = 14.f;
        carn.diet = pg::Diet::Carnivore;
        carn.biome = pg::CreatureBiome::TemperateForest;
        pg::Ecology biped;
        biped.bodyMassKg = 30.f;
        biped.locomotion = pg::Locomotion::Biped;
        biped.diet = pg::Diet::Omnivore;
        biped.climate = pg::Climate::Tropical;
        biped.biome = pg::CreatureBiome::Jungle;
        pg::Ecology polar;
        polar.bodyMassKg = 220.f;
        polar.diet = pg::Diet::Herbivore;
        polar.climate = pg::Climate::Polar;
        polar.biome = pg::CreatureBiome::Tundra;
        pg::Ecology serp;
        serp.bodyMassKg = 25.f;
        serp.locomotion = pg::Locomotion::Serpentine;
        serp.diet = pg::Diet::Carnivore;
        serp.climate = pg::Climate::Arid;
        serp.biome = pg::CreatureBiome::Desert;
        std::vector<Actor> row;
        row.push_back(creatureActor(polar, 5u, cRes, false, profile));
        row.push_back(creatureActor(herb, 42u, cRes, false, profile));
        row.push_back(creatureActor(biped, 11u, cRes, false, fuhgl::math::radians(-30.f)));
        row.push_back(creatureActor(carn, 7u, cRes, false, profile));
        row.push_back(creatureActor(serp, 99u, cRes, false, profile));
        if (!shootRow(row, args.prefix + "_creatures.png", 4.f, 1.1f, 0.4f)) return 1;
    }
    // --- 2. humans: sex x age ---
    if (args.only.empty() || args.only == "humans")
    {
        std::vector<Actor> row;
        row.push_back(humanActor(pg::Sex::Male, 84.f, 31u, 0.15f, 0.4f, hRes, false, 0.1f, -1.f, 0.4f));
        row.push_back(humanActor(pg::Sex::Female, 76.f, 32u, 0.55f, 0.9f, hRes, false, -0.1f));
        row.push_back(humanActor(pg::Sex::Male, 38.f, 33u, 0.8f, 1.0f, hRes, false, 0.15f, -1.f, 0.45f));
        row.push_back(humanActor(pg::Sex::Female, 29.f, 34u, 0.25f, 0.15f, hRes, false, -0.1f));
        row.push_back(humanActor(pg::Sex::Female, 15.f, 35u, 0.4f, 0.6f, hRes, false, 0.1f));
        row.push_back(humanActor(pg::Sex::Male, 11.f, 36u, 0.3f, 0.3f, hRes, false, -0.1f));
        row.push_back(humanActor(pg::Sex::Female, 6.f, 37u, 0.65f, 0.95f, hRes, false, 0.1f));
        row.push_back(humanActor(pg::Sex::Male, 1.f, 38u, 0.2f, 0.2f, hRes, false, -0.1f));
        if (!shootRow(row, args.prefix + "_humans.png", 3.f, 0.75f, 0.5f)) return 1;
    }
    // --- 2b. portraits: carved eye sockets + lids, nose ridge/wings/nostrils, lips, brows,
    //        lashes, stubble/beard, ageing lines, zombie face ---
    if (args.only.empty() || args.only == "faces" || args.only == "dental")
    {
        const bool dental = args.only == "dental";
        std::vector<Actor> row;
        // one detail-region head per tile: rendered alone, center crop, 2x2 grid
        struct Who { pg::Sex sex; float age; unsigned seed; float skin, hair, fat; bool zombie; };
        Who who[4] = {{pg::Sex::Female, 29.f, 34u, 0.25f, 0.15f, 0.35f, false},
                            {pg::Sex::Male, 38.f, 33u, 0.8f, 1.0f, 0.45f, false},
                            {pg::Sex::Male, 84.f, 31u, 0.15f, 0.4f, 0.4f, false},
                            {pg::Sex::Male, 45.f, 51u, 0.3f, 0.7f, 0.35f, true}};
        if (dental) who[2] = {pg::Sex::Female, 35.f, 52u, 0.55f, 0.65f, 0.35f, true};
        const int fr = static_cast<int>(240 * args.res);
        const int W = args.width, Hh = args.height, tw = W / 2, th = Hh / 2;
        std::vector<unsigned char> grid(static_cast<std::size_t>(W) * Hh * 4, 255);
        for (int k = 0; k < 4; ++k) {
            std::vector<Actor> one;
            one.push_back(humanActor(who[k].sex, who[k].age, who[k].seed, who[k].skin, who[k].hair, fr, who[k].zombie,
                                     0.3f, -1.f, who[k].fat, -1.f, {}, 1,
                                     dental && !who[k].zombie ? 0.40f : 0.f));
            pg::HumanTraits t;
            t.sex = who[k].sex;
            t.ageYears = who[k].age;
            const pg::HumanBlueprint hb = pg::deriveHumanBlueprint(t, who[k].seed);
            const float headY = hb.legLength + hb.trunkLength + hb.neckLength + 0.5f * hb.headHeight -
                                (who[k].zombie ? 0.1f * hb.headHeight : 0.f) - 0.04f * hb.stature * hb.kyphosis;
            const float hz = 0.07f * hb.stature * hb.kyphosis;
            const Vec3 cp{0.25f, headY + 0.08f, hz + 0.95f}, ct{0.f, headY - 0.01f, hz};
            std::vector<unsigned char> px;
            if (!shootRow(one, "", 0.f, 0.f, 0.f, &cp, &ct, &px)) return 1;
            const int ox = (k % 2) * tw, oy = (1 - k / 2) * th; // GL rows bottom-up
            for (int y = 0; y < th; ++y)
                std::memcpy(&grid[(static_cast<std::size_t>(oy + y) * W + ox) * 4],
                            &px[(static_cast<std::size_t>((Hh - th) / 2 + y) * W + (W - tw) / 2) * 4],
                            static_cast<std::size_t>(tw) * 4);
        }
        const std::string fp = args.prefix + (dental ? "_dental.png" : "_faces.png");
        if (!fuhglgraphics::screenshot::writePng(fp.c_str(), grid.data(), W, Hh)) return 1;
        std::fprintf(stderr, "creature_lineup: wrote %s\n", fp.c_str());
    }
    // --- 3. zombie mode on humans and creatures ---
    if (args.only.empty() || args.only == "zombies")
    {
        pg::Ecology herb;
        herb.bodyMassKg = 80.f;
        herb.diet = pg::Diet::Herbivore;
        herb.biome = pg::CreatureBiome::Savanna;
        pg::Ecology carn;
        carn.bodyMassKg = 14.f;
        carn.diet = pg::Diet::Carnivore;
        carn.biome = pg::CreatureBiome::TemperateForest;
        std::vector<Actor> row;
        row.push_back(creatureActor(herb, 42u, cRes, true, profile));
        row.push_back(humanActor(pg::Sex::Male, 45.f, 51u, 0.3f, 0.7f, hRes, true, 0.2f));
        row.push_back(humanActor(pg::Sex::Female, 27.f, 52u, 0.6f, 0.9f, hRes, true, -0.15f));
        row.push_back(humanActor(pg::Sex::Male, 9.f, 53u, 0.2f, 0.2f, hRes, true, 0.1f));
        row.push_back(humanActor(pg::Sex::Female, 72.f, 54u, 0.15f, 0.5f, hRes, true, -0.2f));
        row.push_back(creatureActor(carn, 7u, cRes, true, profile));
        if (!shootRow(row, args.prefix + "_zombies.png", 3.f, 0.8f, 0.5f)) return 1;
    }
    // --- 3b. zombie closeups: large open wounds (torn chest with ribs, neck bite, torn cheek
    //         with teeth, limb stripped to the bone, thigh chunk) ---
    if (args.only.empty() || args.only == "wounds")
    {
        const int W = args.width, Hh = args.height, tw = W / 2, th = Hh / 2;
        std::vector<unsigned char> grid(static_cast<std::size_t>(W) * Hh * 4, 255);
        const auto tile = [&](int k, Actor a, const Vec3& cp, const Vec3& ct) {
            std::vector<Actor> one;
            one.push_back(std::move(a));
            std::vector<unsigned char> px;
            if (!shootRow(one, "", 0.f, 0.f, 0.f, &cp, &ct, &px)) return false;
            const int ox = (k % 2) * tw, oy = (1 - k / 2) * th;
            for (int y = 0; y < th; ++y)
                std::memcpy(&grid[(static_cast<std::size_t>(oy + y) * W + ox) * 4],
                            &px[(static_cast<std::size_t>((Hh - th) / 2 + y) * W + (W - tw) / 2) * 4],
                            static_cast<std::size_t>(tw) * 4);
            return true;
        };
        const int ur = static_cast<int>(320 * args.res);
        if (!tile(0, humanActor(pg::Sex::Male, 45.f, 51u, 0.3f, 0.7f, ur, true, 0.35f, -1.f, 0.35f, -1.f, {}, 2),
                  {0.3f, 1.45f, 1.6f}, {0.f, 1.3f, 0.f})) return 1;
        if (!tile(1, humanActor(pg::Sex::Female, 27.f, 52u, 0.6f, 0.9f, ur, true, -0.35f, -1.f, 0.35f, -1.f, {}, 2),
                  {-0.3f, 1.4f, 1.55f}, {0.f, 1.25f, 0.f})) return 1;
        if (!tile(2, humanActor(pg::Sex::Male, 70.f, 57u, 0.5f, 0.3f, ur, true, 0.6f, -1.f, 0.4f, -1.f, {}, 2),
                  {0.5f, 1.4f, 1.5f}, {0.f, 1.25f, 0.f})) return 1;
        pg::Ecology herb;
        herb.bodyMassKg = 80.f;
        herb.diet = pg::Diet::Herbivore;
        herb.biome = pg::CreatureBiome::Savanna;
        if (!tile(3, creatureActor(herb, 42u, static_cast<int>(170 * args.res), true, fuhgl::math::radians(-90.f)),
                  {0.f, 1.3f, 2.6f}, {0.f, 0.75f, 0.f})) return 1;
        const std::string fp = args.prefix + "_wounds.png";
        if (!fuhglgraphics::screenshot::writePng(fp.c_str(), grid.data(), W, Hh)) return 1;
        std::fprintf(stderr, "creature_lineup: wrote %s\n", fp.c_str());
    }
    // --- 4. walk cycle poses (IK on the ground, arm swing; zombie shuffle) ---
    if (args.only.empty() || args.only == "walk")
    {
        const float side = fuhgl::math::radians(-80.f);
        pg::Ecology herb;
        herb.bodyMassKg = 80.f;
        herb.diet = pg::Diet::Herbivore;
        herb.biome = pg::CreatureBiome::Savanna;
        std::vector<Actor> row;
        row.push_back(humanActor(pg::Sex::Female, 29.f, 34u, 0.25f, 0.15f, hRes, false, side, 0.3f));
        row.push_back(humanActor(pg::Sex::Male, 38.f, 33u, 0.8f, 1.0f, hRes, false, side, 0.85f, 0.45f));
        row.push_back(creatureActor(herb, 42u, cRes, false, side, 0.2f));
        row.push_back(humanActor(pg::Sex::Male, 45.f, 51u, 0.3f, 0.7f, hRes, true, side, 0.5f));
        if (!shootRow(row, args.prefix + "_walk.png", 3.f, 0.75f, 0.45f)) return 1;
    }
    // --- 5. rigged + skinned: generated ONCE in the bind pose, animated by the baked walk clip
    //        (linear blend skinning, G14 GPU palette) — no re-meshing per frame ---
    if (args.only.empty() || args.only == "skinned")
    {
        const float side = fuhgl::math::radians(-80.f);
        pg::Ecology herb;
        herb.bodyMassKg = 80.f;
        herb.diet = pg::Diet::Herbivore;
        herb.biome = pg::CreatureBiome::Savanna;
        const std::string g = args.glbDir;
        std::vector<Actor> row;
        row.push_back(humanActor(pg::Sex::Female, 29.f, 34u, 0.25f, 0.15f, hRes, false, side, -1.f, 0.35f, 0.3f,
                                 g.empty() ? "" : g + "/human_female.glb"));
        row.push_back(humanActor(pg::Sex::Male, 38.f, 33u, 0.8f, 1.0f, hRes, false, side, -1.f, 0.45f, 0.85f,
                                 g.empty() ? "" : g + "/human_male.glb"));
        row.push_back(creatureActor(herb, 42u, cRes, false, side, -1.f, 0.2f,
                                    g.empty() ? "" : g + "/creature_herbivore.glb"));
        row.push_back(humanActor(pg::Sex::Male, 45.f, 51u, 0.3f, 0.7f, hRes, true, side, -1.f, 0.35f, 0.5f,
                                 g.empty() ? "" : g + "/zombie_male.glb"));
        if (!shootRow(row, args.prefix + "_skinned.png", 3.f, 0.75f, 0.45f)) return 1;
    }
    std::fprintf(stderr, "creature_lineup: done (GL %d.%d %s)\n", fuhgl::gl::version().major,
                 fuhgl::gl::version().minor, fuhgl::gl::queryDeviceInfo().renderer.c_str());
    return 0;
}
