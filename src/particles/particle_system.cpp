#include "fuhglgraphics/particles/particle_system.hpp"
#include "fuhglgraphics/render/fire.hpp"

#include "particle_glsl.hpp"
#include "../render/transparent_pass_state.hpp"

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/gl/state.hpp>
#include <fuhgl/gl/texture.hpp>
#include <fuhgl/render/material.hpp>

#include <algorithm>
#include <array>
#include <new>
#include <limits>
#include <utility>
#include <cmath>
#include <cstdio>
#include <string>

namespace fuhglgraphics::particles {

namespace {
constexpr std::size_t particleBytes = 16 * sizeof(float);
constexpr fuhgl::gl::GLbitfield bufferUpdateBarrier = 0x0200u; // GL_BUFFER_UPDATE_BARRIER_BIT

// Never convert an unbounded float to int. Keep only the fractional remainder,
// including when a full emitter must drop some or all of the requested births.
int boundedEmission(float& accumulator, float rate, float dt, int capacity) {
    if (!std::isfinite(rate) || rate <= 0.f || !std::isfinite(dt) || dt <= 0.f)
        return 0;
    const float requested = accumulator + rate * dt;
    if (!std::isfinite(requested)) {
        accumulator = 0.f;
        return capacity;
    }
    const float whole = std::floor(requested);
    accumulator = requested - whole;
    return whole >= static_cast<float>(capacity) ? capacity : static_cast<int>(whole);
}

// Reserve space for the rate's integral births first; clamp the additional
// integer request before adding it, even for INT_MAX or an exhausted pool.
int boundedBirths(float& accumulator, float rate, float dt, int capacity, int burstCount) {
    const int rateCount = boundedEmission(accumulator, rate, dt, capacity);
    return rateCount + std::clamp(burstCount, 0, capacity - rateCount);
}

bool validLifetime(float lifetime) {
    return std::isfinite(lifetime) && lifetime > 0.f &&
           lifetime <= std::numeric_limits<float>::max() / 2.f;
}

// Zero the existing store in bounded chunks (also supported on GLES/WebGL 2).
// Preserve the caller's generic binding and leave indexed bindings/VAOs intact.
void clearBuffer(const fuhgl::Buffer& buffer, fuhgl::Buffer::Target target,
                 fuhgl::gl::GLenum binding, std::size_t bytes) {
    using namespace fuhgl::gl;
    static constexpr std::array<std::uint32_t, 16384> zeros{};
    GLint previous = 0;
    functions().glGetIntegerv(binding, &previous);
    buffer.bind();
    for (std::size_t offset = 0; offset < bytes; offset += sizeof(zeros)) {
        const auto count = std::min(sizeof(zeros), bytes - offset);
        buffer.setSubData(static_cast<GLintptr>(offset), static_cast<GLsizeiptr>(count), zeros.data());
    }
    functions().glBindBuffer(static_cast<GLenum>(target), static_cast<GLuint>(previous));
}
bool createBillboard(fuhgl::render::Material& material, const char* fragment) {
    if (!material.create()) return false;
    fuhgl::Shader vs(fuhgl::Shader::Type::Vertex), fs(fuhgl::Shader::Type::Fragment);
    if (!vs.compile(kBillboardVert) || !fs.compile(fragment)) {
        std::fprintf(stderr, "ParticleSystem: billboard shader: %s%s\n", vs.infoLog().c_str(),
                     fs.infoLog().c_str());
        return false;
    }
    material.program().attach(vs);
    material.program().attach(fs);
    if (!material.program().link()) {
        std::fprintf(stderr, "ParticleSystem: billboard link: %s\n", material.program().infoLog().c_str());
        return false;
    }
    return true;
}
} // namespace

// --- CpuSim (pure, no GL) -------------------------------------------------------------

float CpuSim::nextRand() {
    rng = rng * 1664525u + 1013904223u;
    return static_cast<float>(rng & 0xFFFFFFu) / static_cast<float>(0x1000000u);
}

void CpuSim::reset(unsigned seed) {
    particles.clear();
    emitAcc = 0.f;
    rng = seed ? seed : 1u;
}

void CpuSim::emit(const EmitterConfig& cfg, float dt, int capacity) {
    emit(cfg, dt, capacity, 0);
}

void CpuSim::emit(const EmitterConfig& cfg, float dt, int capacity, int burstCount) {
    if (!validLifetime(cfg.lifetime) || !std::isfinite(dt) || dt <= 0.f) return;
    const int available = std::max(0, std::clamp(capacity, 0, maxParticleCapacity) - alive());
    const int n = boundedBirths(emitAcc, cfg.rate, dt, available, burstCount);
    const fuhgl::math::Vec3 dir = fuhgl::math::normalize(cfg.direction);
    for (int i = 0; i < n; ++i) {
        const float r1 = nextRand(), r2 = nextRand(), r3 = nextRand(), r4 = nextRand();
        const float r5 = nextRand();
        const fuhgl::math::Vec3 jitter{(r1 - 0.5f) * 2.f, (r2 - 0.5f) * 2.f, (r3 - 0.5f) * 2.f};
        Particle p;
        p.pos = cfg.position;
        if (cfg.spawnBox.x > 0.f || cfg.spawnBox.y > 0.f || cfg.spawnBox.z > 0.f) {
            const float b1 = nextRand(), b2 = nextRand(), b3 = nextRand();
            p.pos = p.pos + fuhgl::math::Vec3{(b1 * 2.f - 1.f) * cfg.spawnBox.x, (b2 * 2.f - 1.f) * cfg.spawnBox.y,
                                              (b3 * 2.f - 1.f) * cfg.spawnBox.z};
        }
        p.vel = dir * cfg.speed + jitter * (cfg.spread * cfg.speed);
        p.maxLife = cfg.lifetime * (0.5f + r4);
        p.life = p.maxLife;
        p.size = cfg.size;
        p.color = cfg.color;
        p.alpha = cfg.alpha;
        p.seed = r5 * 1000.f;
        particles.push_back(p);
    }
}

void CpuSim::integrate(const EmitterConfig& cfg, float dt) {
    if (!std::isfinite(dt) || dt <= 0.f) return;
    for (Particle& p : particles) {
        if (p.life <= 0.f) continue;
        p.life -= dt;
        p.vel += (cfg.wind + fuhgl::math::Vec3{0.f, cfg.gravity, 0.f}) * dt;
        p.vel = p.vel * std::exp(-cfg.drag * dt);
        p.pos = p.pos + p.vel * dt;
        p.size = cfg.size + cfg.grow * (p.maxLife - p.life);
    }
    particles.erase(std::remove_if(particles.begin(), particles.end(),
                                   [](const Particle& p) { return p.life <= 0.f; }),
                    particles.end());
}

int CpuSim::alive() const { return static_cast<int>(particles.size()); }

// --- ParticleSystem -------------------------------------------------------------------

struct ParticleSystem::Impl {
    // GPU path (GL >= 4.3)
    fuhgl::Buffer ssbo;   // binding 0: Particle[]
    fuhgl::Buffer counter; // binding 1: uint count
    fuhgl::Program emitProg, integrateProg;
    // CPU fallback path
    CpuSim sim;
    fuhgl::Buffer instanceVbo;
    std::vector<float> cpuUpload;
    // shared render path
    fuhgl::render::Material billboardMat;
    fuhgl::render::Material forwardBillboardMat; // sampler-free fragment variant
    fuhgl::render::Material texturedBillboardMat, texturedForwardBillboardMat;
    const fuhgl::Texture* spriteTexture = nullptr;
    bool texturedReady = false;
    mutable int spriteUnit = 0; // selected at begin*Pass, distinct from sampled scene depth
    fuhgl::VertexArray vaoGpu, vaoCpu;
    fuhgl::Buffer quadVbo;
    float emitAcc = 0.f;
    unsigned frameSeed = 0;

    bool clearSlots(bool gpu, int capacity) {
        using namespace fuhgl::gl;
        const auto bytes = static_cast<std::size_t>(capacity) * particleBytes;
        if (gpu) {
            memoryBarrier(bufferUpdateBarrier);
            clearBuffer(ssbo, fuhgl::Buffer::Target::ShaderStorage, GL_SHADER_STORAGE_BUFFER_BINDING, bytes);
            clearBuffer(counter, fuhgl::Buffer::Target::ShaderStorage, GL_SHADER_STORAGE_BUFFER_BINDING,
                        2 * sizeof(unsigned));
        } else {
            constexpr GLenum arrayBufferBinding = 0x8894; // GL_ARRAY_BUFFER_BINDING
            clearBuffer(instanceVbo, fuhgl::Buffer::Target::Array, arrayBufferBinding, bytes);
        }
        if (lastError() != Error::NoError) {
            std::fprintf(stderr, "ParticleSystem: unable to clear particle buffers\n");
            return false;
        }
        return true;
    }
};

ParticleSystem::ParticleSystem() = default;
ParticleSystem::~ParticleSystem() = default;
ParticleSystem::ParticleSystem(ParticleSystem&&) noexcept = default;
ParticleSystem& ParticleSystem::operator=(ParticleSystem&&) noexcept = default;

bool ParticleSystem::create(int maxParticles, const EmitterConfig& cfg) try {
    if (maxParticles <= 0 || maxParticles > maxParticleCapacity || !fuhgl::gl::isInitialized())
        return false;
    // Stage resources so an invalid request or failed initialization cannot
    // partially overwrite a working system. The caller owns the GL context.
    auto candidate = std::make_unique<Impl>();
    Impl& im = *candidate;
    im.sim.reset(cfg.seed);
    const fuhgl::gl::Version v = fuhgl::gl::version();
    const bool gpu = v.atLeast(4, 3) && fuhgl::gl::functions().glDispatchCompute != nullptr;

    // shared: quad corners (TRIANGLE_STRIP) + billboard program
    const float quad[8] = {-1.f, -1.f, 1.f, -1.f, -1.f, 1.f, 1.f, 1.f};
    if (!im.quadVbo.create(fuhgl::Buffer::Target::Array)) return false;
    im.quadVbo.bind();
    im.quadVbo.setData(sizeof(quad), quad, fuhgl::Buffer::Usage::StaticDraw);

    // Compile both variants from the same shader source. Keeping the sampler
    // out of the forward program entirely also avoids texture feedback checks
    // on WebGL when the depth texture is attached to the draw framebuffer.
    std::string forwardSource = kBillboardFrag;
    const auto versionEnd = forwardSource.find('\n');
    if (versionEnd == std::string::npos) return false;
    forwardSource.insert(versionEnd + 1, "#define FUH_PARTICLE_FORWARD 1\n");
    if (!createBillboard(im.billboardMat, kBillboardFrag) ||
        !createBillboard(im.forwardBillboardMat, forwardSource.c_str())) return false;

    const std::size_t bytes = static_cast<std::size_t>(maxParticles) * particleBytes; // 4x vec4
    if (gpu) {
        if (!im.ssbo.create(fuhgl::Buffer::Target::ShaderStorage)) return false;
        im.ssbo.bind();
        im.ssbo.setData(static_cast<fuhgl::gl::GLsizeiptr>(bytes), nullptr, fuhgl::Buffer::Usage::DynamicDraw);
        if (!im.counter.create(fuhgl::Buffer::Target::ShaderStorage)) return false;
        im.counter.bind();
        const unsigned zeros[2] = {0, 0}; // emitted, alive
        im.counter.setData(sizeof(zeros), zeros, fuhgl::Buffer::Usage::DynamicDraw);

        auto compileComp = [](fuhgl::Program& prog, const char* src, const char* name) {
            fuhgl::Shader cs(fuhgl::Shader::Type::Compute);
            if (!cs.compile(src)) {
                std::fprintf(stderr, "ParticleSystem: %s compute: %s\n", name, cs.infoLog().c_str());
                return false;
            }
            if (!prog.create()) return false;
            prog.attach(cs);
            if (!prog.link()) {
                std::fprintf(stderr, "ParticleSystem: %s link: %s\n", name, prog.infoLog().c_str());
                return false;
            }
            return true;
        };
        if (!compileComp(im.emitProg, kEmitComp, "emit") || !compileComp(im.integrateProg, kIntegrateComp, "integrate"))
            return false;
        im.emitProg.bindShaderStorageBlock("Particles", 0);
        im.emitProg.bindShaderStorageBlock("Counter", 1);
        im.integrateProg.bindShaderStorageBlock("Particles", 0);

        // VAO: quad at attrib 0, SSBO as divisor-1 instance attributes 4..7 (like GpuCuller)
        if (!im.vaoGpu.create()) return false;
        im.vaoGpu.bind();
        fuhgl::gl::functions().glBindBuffer(fuhgl::gl::GL_ARRAY_BUFFER, im.quadVbo.id());
        im.vaoGpu.setAttrib(0, 2, fuhgl::gl::GL_FLOAT, false, 2 * sizeof(float), 0);
        im.vaoGpu.enableAttrib(0);
        fuhgl::gl::functions().glBindBuffer(fuhgl::gl::GL_ARRAY_BUFFER, im.ssbo.id());
        for (int k = 0; k < 4; ++k) {
            im.vaoGpu.setAttrib(4 + k, 4, fuhgl::gl::GL_FLOAT, false, 4 * 4 * sizeof(float),
                                static_cast<fuhgl::gl::GLintptr>(k * 4 * sizeof(float)));
            im.vaoGpu.enableAttrib(4 + k);
            im.vaoGpu.setDivisor(4 + k, 1);
        }
    } else {
        // CPU fallback: dynamic instance VBO with the same 4x vec4 layout
        im.sim.particles.reserve(static_cast<std::size_t>(maxParticles));
        im.cpuUpload.reserve(static_cast<std::size_t>(maxParticles) * 16);
        if (!im.instanceVbo.create(fuhgl::Buffer::Target::Array)) return false;
        im.instanceVbo.bind();
        im.instanceVbo.setData(static_cast<fuhgl::gl::GLsizeiptr>(bytes), nullptr, fuhgl::Buffer::Usage::StreamDraw);
        if (!im.vaoCpu.create()) return false;
        im.vaoCpu.bind();
        fuhgl::gl::functions().glBindBuffer(fuhgl::gl::GL_ARRAY_BUFFER, im.quadVbo.id());
        im.vaoCpu.setAttrib(0, 2, fuhgl::gl::GL_FLOAT, false, 2 * sizeof(float), 0);
        im.vaoCpu.enableAttrib(0);
        fuhgl::gl::functions().glBindBuffer(fuhgl::gl::GL_ARRAY_BUFFER, im.instanceVbo.id());
        for (int k = 0; k < 4; ++k) {
            im.vaoCpu.setAttrib(4 + k, 4, fuhgl::gl::GL_FLOAT, false, 4 * 4 * sizeof(float),
                                static_cast<fuhgl::gl::GLintptr>(k * 4 * sizeof(float)));
            im.vaoCpu.enableAttrib(4 + k);
            im.vaoCpu.setDivisor(4 + k, 1);
        }
    }
    fuhgl::VertexArray::unbind();
    if (!im.clearSlots(gpu, maxParticles)) return false;
    impl_ = std::move(candidate);
    emitter_ = cfg;
    maxParticles_ = maxParticles;
    gpu_ = gpu;
    time_ = 0.f;
    ready_ = true;
    return true;
} catch (const std::bad_alloc&) {
    std::fprintf(stderr, "ParticleSystem: unable to allocate particle resources\n");
    return false;
}

bool ParticleSystem::reset(const EmitterConfig& cfg) {
    if (!isReady() || !fuhgl::gl::isInitialized()) return false;
    impl_->spriteTexture = nullptr;
    if (!impl_->clearSlots(gpu_, maxParticles_)) {
        ready_ = false;
        return false;
    }
    impl_->sim.reset(cfg.seed);
    impl_->cpuUpload.clear();
    impl_->emitAcc = 0.f;
    impl_->frameSeed = 0;
    emitter_ = cfg;
    time_ = 0.f;
    return true;
}

void ParticleSystem::setEmitter(const EmitterConfig& cfg) { emitter_ = cfg; }

bool ParticleSystem::setSpriteTexture(const fuhgl::Texture* texture) try {
    if (!isReady()) return false;
    if (!texture) {
        impl_->spriteTexture = nullptr;
        return true;
    }
    if (!fuhgl::gl::isInitialized() || !*texture ||
        texture->target() != fuhgl::Texture::Target::Tex2D ||
        texture->width() <= 0 || texture->height() <= 0 ||
        texture->internalFormat() != fuhgl::gl::GL_RGBA8) return false;
    if (!impl_->texturedReady) {
        std::string source = kBillboardFrag;
        const auto versionEnd = source.find('\n');
        if (versionEnd == std::string::npos) return false;
        source.insert(versionEnd + 1, "#define FUH_PARTICLE_TEXTURE 1\n");
        auto forwardSource = source;
        forwardSource.insert(versionEnd + 1, "#define FUH_PARTICLE_FORWARD 1\n");
        fuhgl::render::Material deferred, forward;
        if (!createBillboard(deferred, source.c_str()) ||
            !createBillboard(forward, forwardSource.c_str())) return false;
        impl_->texturedBillboardMat = std::move(deferred);
        impl_->texturedForwardBillboardMat = std::move(forward);
        impl_->texturedReady = true;
    }
    impl_->spriteTexture = texture;
    return true;
} catch (const std::bad_alloc&) {
    return false;
}

const fuhgl::Texture* ParticleSystem::spriteTexture() const {
    return isReady() ? impl_->spriteTexture : nullptr;
}

void ParticleSystem::update(float dt) {
    update(dt, 0);
}

void ParticleSystem::update(float dt, int burstCount) {
    if (!isReady() || !std::isfinite(dt) || dt <= 0.f) return;
    time_ += dt; // G35: drives the uTime flame-flicker uniform in beginPass
    Impl& im = *impl_;
    if (gpu_) {
        const int n = validLifetime(emitter_.lifetime)
            ? boundedBirths(im.emitAcc, emitter_.rate, dt, maxParticles_, burstCount) : 0;
        im.ssbo.bindBase(0);
        im.counter.bindBase(1);
        if (n > 0) {
            // Restart the write cursor on wrap, preserving live slots that will
            // not be overwritten. The shader updates the alive count per slot.
            unsigned emitted = 0;
            im.counter.getSubData(0, sizeof(emitted), &emitted);
            if (emitted + static_cast<unsigned>(n) > static_cast<unsigned>(maxParticles_)) {
                emitted = 0;
                im.counter.setSubData(0, sizeof(emitted), &emitted);
            }
            im.emitProg.use();
            im.emitProg.setUniform("uEmitCount", n);
            im.emitProg.setUniform("uMax", static_cast<unsigned>(maxParticles_));
            im.emitProg.setUniform("uPos", emitter_.position);
            im.emitProg.setUniform("uSpawnBox", emitter_.spawnBox);
            im.emitProg.setUniform("uDir", fuhgl::math::normalize(emitter_.direction));
            im.emitProg.setUniform("uSpeed", emitter_.speed);
            im.emitProg.setUniform("uSpread", emitter_.spread);
            im.emitProg.setUniform("uLifetime", emitter_.lifetime);
            im.emitProg.setUniform("uSize", emitter_.size);
            im.emitProg.setUniform("uColor", emitter_.color);
            im.emitProg.setUniform("uAlpha", emitter_.alpha);
            im.emitProg.setUniform("uSeed", emitter_.seed + im.frameSeed);
            fuhgl::gl::dispatchCompute(static_cast<fuhgl::gl::GLuint>((n + 63) / 64), 1, 1);
            fuhgl::gl::memoryBarrier(fuhgl::gl::GL_SHADER_STORAGE_BARRIER_BIT);
        }
        im.integrateProg.use();
        im.integrateProg.setUniform("uDt", dt);
        im.integrateProg.setUniform("uMax", static_cast<unsigned>(maxParticles_));
        im.integrateProg.setUniform("uGravity", emitter_.gravity);
        im.integrateProg.setUniform("uWind", emitter_.wind);
        im.integrateProg.setUniform("uDrag", emitter_.drag);
        im.integrateProg.setUniform("uSize0", emitter_.size);
        im.integrateProg.setUniform("uGrow", emitter_.grow);
        fuhgl::gl::dispatchCompute(static_cast<fuhgl::gl::GLuint>((maxParticles_ + 63) / 64), 1, 1);
        fuhgl::gl::memoryBarrier(fuhgl::gl::GL_SHADER_STORAGE_BARRIER_BIT | fuhgl::gl::GL_VERTEX_ATTRIB_ARRAY_BARRIER_BIT | bufferUpdateBarrier);
        ++im.frameSeed;
    } else {
        im.sim.emit(emitter_, dt, maxParticles_, burstCount);
        im.sim.integrate(emitter_, dt);
        // upload alive particles into the instance VBO (4x vec4 per particle)
        auto& data = im.cpuUpload;
        data.clear();
        for (const CpuSim::Particle& p : im.sim.particles) {
            const float a[4] = {p.pos.x, p.pos.y, p.pos.z, p.size};
            const float b[4] = {p.vel.x, p.vel.y, p.vel.z, p.life};
            const float c[4] = {p.color.x, p.color.y, p.color.z, p.alpha};
            const float d[4] = {p.maxLife, p.seed, 0.f, 0.f};
            data.insert(data.end(), a, a + 4);
            data.insert(data.end(), b, b + 4);
            data.insert(data.end(), c, c + 4);
            data.insert(data.end(), d, d + 4);
        }
        im.instanceVbo.bind();
        const auto bytes = static_cast<fuhgl::gl::GLsizeiptr>(data.size() * sizeof(float));
        if (!data.empty()) im.instanceVbo.setSubData(0, bytes, data.data());
    }
}

int ParticleSystem::aliveCount() {
    if (!isReady()) return 0;
    if (!gpu_) return impl_->sim.alive();
    unsigned count[2] = {0, 0};
    impl_->counter.bind();
    impl_->counter.getSubData(0, sizeof(count), count);
    return static_cast<int>(count[1]);
}

void ParticleSystem::beginPass(const fuhgl::Camera& camera, float aspect, int viewportW, int viewportH,
                               int depthTexUnit) const {
    if (!isReady()) return;
    impl_->spriteUnit = depthTexUnit == 0 ? 1 : 0;
    setBillboardUniforms(camera, aspect, false);
    auto& p = (impl_->spriteTexture ? impl_->texturedBillboardMat : impl_->billboardMat).program();
    p.setUniform("uViewport", fuhgl::math::Vec2(static_cast<float>(viewportW), static_cast<float>(viewportH)));
    p.setUniform("uSceneDepth", depthTexUnit);
    p.setUniform("uCsZNear", camera.zNear());
    p.setUniform("uCsZFar", camera.zFar());
}

void ParticleSystem::beginForwardPass(const fuhgl::Camera& camera, float aspect) const {
    if (!isReady()) return;
    impl_->spriteUnit = 0;
    setBillboardUniforms(camera, aspect, true);
}

void ParticleSystem::setBillboardUniforms(const fuhgl::Camera& camera, float aspect, bool forward) const {
    auto& material = impl_->spriteTexture
        ? (forward ? impl_->texturedForwardBillboardMat : impl_->texturedBillboardMat)
        : (forward ? impl_->forwardBillboardMat : impl_->billboardMat);
    auto& p = material.program();
    material.bind();
    if (impl_->spriteTexture) p.setUniform("uSpriteTexture", impl_->spriteUnit);
    const fuhgl::math::Mat4 view = camera.view();
    p.setUniform("uViewProj", camera.viewProj(aspect));
    p.setUniform("uInvView", view.inverse());
    p.setUniform("uBlendMode", emitter_.blend == BlendMode::Additive ? 0 : 1);
    p.setUniform("uFlame", emitter_.flame ? 1 : 0); // G35 flame mode
    const bool clouds = !emitter_.flame && emitter_.volume > 0.f;
    p.setUniform("uVolume", clouds ? emitter_.volume : 0.f);
    if (clouds) {
        const auto view = camera.view();
        const auto to = normalize(cloudToLight_);
        // The rows of the view matrix are the billboard axes: right, up, toward the camera.
        p.setUniform("uCloudToLight", fuhgl::math::Vec3{view(0, 0) * to.x + view(0, 1) * to.y + view(0, 2) * to.z,
                                                       view(1, 0) * to.x + view(1, 1) * to.y + view(1, 2) * to.z,
                                                       view(2, 0) * to.x + view(2, 1) * to.y + view(2, 2) * to.z});
        p.setUniform("uCloudLight", cloudLight_);
        p.setUniform("uCloudAmbient", cloudAmbient_);
        p.setUniform("uCloudGlow", cloudGlow_);
        p.setUniform("uHeat", emitter_.heat);
    }
    p.setUniform("uStreak", emitter_.flame ? 0.f : emitter_.streak); // G38 rain streaks
    p.setUniform("uTime", time_);
    // Both CPU-uploaded and compute particles carry remaining/max lifetime in
    // their existing attributes. Share the age curves in the billboard shader;
    // no SSBO/VBO layout change, allocation or per-particle CPU curve sampling.
    // Always upload the count, including zero, so neither a cleared curve nor
    // a pooled emitter can read stale keys from an earlier draw.
    const auto uploadCurve = [&p](const ParticleLifetimeCurve& curve,
                                  const char* countName, const char* keysName) {
        p.setUniform(countName, static_cast<int>(curve.size()));
        for (std::size_t i = 0; i < curve.size(); ++i) {
            char name[32];
            std::snprintf(name, sizeof(name), "%s[%u]", keysName, static_cast<unsigned>(i));
            const auto& key = curve.keys()[i];
            p.setUniform(p.uniformLocation(name), fuhgl::math::Vec2(key.progress, key.factor));
        }
    };
    uploadCurve(emitter_.sizeOverLife, "uSizeOverLifeCount", "uSizeOverLife");
    uploadCurve(emitter_.alphaOverLife, "uAlphaOverLifeCount", "uAlphaOverLife");
    // RGB is sampled at the same individual age but applied after shading.
    // Upload zero count too: recycled systems must never inherit earlier RGB keys.
    const auto& colorCurve = emitter_.colorOverLife;
    p.setUniform("uColorOverLifeCount", static_cast<int>(colorCurve.size()));
    for (std::size_t i = 0; i < colorCurve.size(); ++i) {
        char name[32];
        std::snprintf(name, sizeof(name), "uColorOverLife[%u]", static_cast<unsigned>(i));
        const auto& key = colorCurve.keys()[i];
        p.setUniform(p.uniformLocation(name),
                     fuhgl::math::Vec4(key.progress, key.factor.x, key.factor.y, key.factor.z));
    }
    // G44 blackbody coloring (LUT computed once per process from the Planck integral)
    p.setUniform("uTemperature", emitter_.temperature);
    if (emitter_.temperature > 0.f) {
        static const auto lut = [] {
            struct L { fuhgl::math::Vec3 c[16]; float l[16]; } t{};
            for (int i = 0; i < 16; ++i) {
                const float T = 500.f + 2100.f * static_cast<float>(i) / 15.f;
                t.c[i] = render::blackbodyRgb(T);
                t.l[i] = render::blackbodyLuminance(T, 1500.f);
            }
            return t;
        }();
        for (int i = 0; i < 16; ++i) {
            char a[32], b[32];
            std::snprintf(a, sizeof(a), "uBBColor[%d]", i);
            std::snprintf(b, sizeof(b), "uBBLum[%d]", i);
            p.setUniform(p.uniformLocation(a), lut.c[i]);
            p.setUniform(p.uniformLocation(b), lut.l[i]);
        }
    }
}

void ParticleSystem::drawPass() const {
    if (!isReady()) return;
    // Keep the caller's texture/sampler and active unit intact. A sampler object
    // left by an opaque pass must not override this texture's sampling settings.
    using namespace fuhgl::gl;
    GLint active = 0, previousTexture = 0, previousSampler = 0;
    const auto unit = GL_TEXTURE0 + static_cast<GLenum>(impl_->spriteUnit);
    const auto& gl = functions();
    // Sampler objects are core in desktop GL 3.3 and GLES 3.0.
    const bool samplerObjects = impl_->spriteTexture && gl.glBindSampler &&
        (fuhgl::gl::version().atLeast(3, 3) || fuhgl::gl::api().es());
    if (impl_->spriteTexture) {
        constexpr GLenum activeTexture = 0x84E0; // GL_ACTIVE_TEXTURE
        gl.glGetIntegerv(activeTexture, &active);
        gl.glActiveTexture(unit);
        gl.glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousTexture);
        if (samplerObjects) {
            gl.glGetIntegerv(GL_SAMPLER_BINDING, &previousSampler);
            gl.glBindSampler(impl_->spriteUnit, 0);
        }
        impl_->spriteTexture->bind(unit);
    }
    if (gpu_) {
        impl_->vaoGpu.bind();
        fuhgl::gl::drawArraysInstanced(fuhgl::gl::Primitive::TriangleStrip, 0, 4, maxParticles_);
    } else {
        impl_->vaoCpu.bind();
        fuhgl::gl::drawArraysInstanced(fuhgl::gl::Primitive::TriangleStrip, 0, 4, impl_->sim.alive());
    }
    fuhgl::VertexArray::unbind();
    if (impl_->spriteTexture) {
        gl.glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previousTexture));
        if (samplerObjects) gl.glBindSampler(impl_->spriteUnit, static_cast<GLuint>(previousSampler));
        gl.glActiveTexture(static_cast<GLenum>(active));
    }
}


std::size_t drawForwardParticles(const fuhgl::Camera& camera, float aspect,
                                 const std::vector<const ParticleSystem*>& systems) {
    if (!std::isfinite(aspect) || aspect <= 0.f ||
        std::none_of(systems.begin(), systems.end(), [](const auto* system) {
            return system && system->isReady();
        })) return 0;
    using namespace fuhgl::gl;
    const render::detail::ScopedTransparentPass restoreState;
    std::size_t drawn = 0;
    for (const ParticleSystem* system : systems) {
        if (!system || !system->isReady()) continue;
        if (system->emitter().blend == BlendMode::Additive)
            blendFunc(BlendFactor::One, BlendFactor::One);
        else
            blendFunc(BlendFactor::SrcAlpha, BlendFactor::OneMinusSrcAlpha);
        system->beginForwardPass(camera, aspect);
        system->drawPass();
        ++drawn;
    }
    return drawn;
}

} // namespace fuhglgraphics::particles
