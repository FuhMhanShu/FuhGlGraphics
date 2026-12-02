/// @file sim_fields.cpp
/// @brief 12d — implementation of the live simulation field atlas (see the header).

#include <fuhglgraphics/gpu/sim_fields.hpp>

#include <fuhglgraphics/world/simulation.hpp>
#include <fuhgl/gl/types.hpp>

#include <cstring>

namespace fuhglgraphics::gpu {

namespace {

/// @brief IEEE 754 binary16 bit pattern of 65504 (largest finite half).
constexpr std::uint16_t kHalfMax = 0x7BFFu;

} // namespace

std::uint16_t packHalfFloat(float value) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    const std::uint16_t sign = static_cast<std::uint16_t>((bits >> 16) & 0x8000u);
    const std::int32_t biased = static_cast<std::int32_t>((bits >> 23) & 0xFFu);
    const std::uint32_t mantissa = bits & 0x7FFFFFu;
    if (biased == 0xFF) // Inf / NaN: the fields are finite — Inf clamps to max, NaN to 0
        return mantissa == 0 ? static_cast<std::uint16_t>(sign | 0x7C00u) : 0;
    std::uint32_t half = 0;
    if (biased != 0 || mantissa != 0) {
        const std::int32_t exp = biased - 127 + 15; // half exponent (bias 15), possibly <= 0
        if (exp >= 0x1F) {
            half = kHalfMax; // overflow -> largest finite half
        } else if (exp <= 0) {
            // subnormal half (|value| < 2^-14): round the 23-bit significand into the
            // 10-bit subnormal field; a round-up to 0x400 lands on 2^-14 = smallest normal
            const std::uint32_t significand = (biased != 0 ? mantissa | 0x800000u : mantissa);
            const int shift = 13 - exp;
            const std::uint32_t q = significand >> shift;
            const std::uint32_t r = significand & ((1u << shift) - 1u);
            const std::uint32_t halfway = 1u << (shift - 1);
            half = q + ((r > halfway || (r == halfway && (q & 1u) != 0u)) ? 1u : 0u);
        } else {
            // normal half: keep 10 mantissa bits, round to nearest even
            const std::uint32_t m = static_cast<std::uint32_t>(exp) << 10 | (mantissa >> 13);
            const std::uint32_t rest = mantissa & 0x1FFFu;
            half = m + ((rest > 0x1000u || (rest == 0x1000u && (m & 1u) != 0u)) ? 1u : 0u);
        }
        half &= 0x7FFFu; // overflow of the rounding cannot exceed kHalfMax here
    }
    return static_cast<std::uint16_t>(sign | half);
}

std::vector<std::uint16_t> packSimFields(const world::WorldSimulation& sim) {
    const int w = sim.width(), h = sim.height();
    if (w <= 0 || h <= 0) return {};
    std::vector<std::uint16_t> out(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
    const std::vector<float>& moisture = sim.moisture();
    const std::vector<float>& surfaceWet = sim.surfaceWet();
    const std::vector<float>& vegetation = sim.vegetation();
    const std::vector<float>& charField = sim.charMap();
    for (std::size_t i = 0; i < out.size(); i += 4) {
        const std::size_t c = i / 4;
        out[i + 0] = packHalfFloat(moisture[c]);
        out[i + 1] = packHalfFloat(surfaceWet[c]);
        out[i + 2] = packHalfFloat(vegetation[c]);
        out[i + 3] = packHalfFloat(charField[c]);
    }
    return out;
}

struct SimFieldTexture::Impl {
    fuhgl::Texture texture;
    int w = 0, h = 0;
    float cell = 0.f, originX = 0.f, originZ = 0.f;
    std::uint64_t uploadedStep = 0; ///< stepCount() of the last upload (0 valid: re-check geometry)
    bool resident = false;
    std::uint64_t uploads = 0;
    std::uint64_t uploadBytes = 0;
};

SimFieldTexture::SimFieldTexture() = default;
SimFieldTexture::~SimFieldTexture() = default;

bool SimFieldTexture::create(const world::WorldSimulation& sim, std::string* err) {
    clear();
    if (sim.width() <= 0 || sim.height() <= 0) {
        if (err) *err = "sim_fields: simulation is not initialized";
        return false;
    }
    const std::vector<std::uint16_t> pixels = packSimFields(sim);
    impl_ = std::make_unique<Impl>();
    Impl& im = *impl_;
    im.w = sim.width();
    im.h = sim.height();
    im.cell = sim.cellSize();
    im.originX = sim.originX();
    im.originZ = sim.originZ();
    im.uploadedStep = sim.stepCount();
    im.texture.create(fuhgl::Texture::Target::Tex2D);
    // setImage2D does NOT bind — the upload must hit THIS texture, not whatever
    // is currently bound (a stale G-buffer attachment would be re-defined/corrupted)
    im.texture.bind();
    im.texture.setImage2D(0, fuhgl::gl::GL_RGBA16F, im.w, im.h, fuhgl::gl::GL_RGBA,
                          fuhgl::gl::GL_HALF_FLOAT, pixels.data());
    im.texture.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_LINEAR);
    im.texture.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_LINEAR);
    im.texture.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_S, fuhgl::gl::GL_CLAMP_TO_EDGE);
    im.texture.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_T, fuhgl::gl::GL_CLAMP_TO_EDGE);
    im.resident = true;
    im.uploads = 1;
    im.uploadBytes = pixels.size() * sizeof(std::uint16_t);
    return true;
}

bool SimFieldTexture::update(const world::WorldSimulation& sim) {
    if (!impl_ || !impl_->resident) return false;
    Impl& im = *impl_;
    const bool sameGrid = sim.width() == im.w && sim.height() == im.h &&
                          sim.cellSize() == im.cell && sim.originX() == im.originX &&
                          sim.originZ() == im.originZ;
    if (!sameGrid) return create(sim); // re-initialized to another grid: reallocate
    if (sim.stepCount() == im.uploadedStep) return true; // unchanged this frame
    const std::vector<std::uint16_t> pixels = packSimFields(sim);
    im.texture.bind(); // setSubImage2D does NOT bind (same bug class as setImage2D)
    im.texture.setSubImage2D(0, 0, 0, im.w, im.h, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_HALF_FLOAT,
                             pixels.data());
    ++im.uploads;
    im.uploadBytes += pixels.size() * sizeof(std::uint16_t);
    im.uploadedStep = sim.stepCount();
    return true;
}

void SimFieldTexture::clear() { impl_.reset(); }

const fuhgl::Texture* SimFieldTexture::texture() const {
    return impl_ && impl_->resident ? &impl_->texture : nullptr;
}
fuhgl::math::Vec2 SimFieldTexture::gridSize() const {
    return impl_ ? fuhgl::math::Vec2(static_cast<float>(impl_->w), static_cast<float>(impl_->h))
                 : fuhgl::math::Vec2{};
}
fuhgl::math::Vec2 SimFieldTexture::origin() const {
    return impl_ ? fuhgl::math::Vec2(impl_->originX, impl_->originZ) : fuhgl::math::Vec2{};
}
float SimFieldTexture::cellSize() const { return impl_ ? impl_->cell : 0.f; }
std::uint64_t SimFieldTexture::uploads() const { return impl_ ? impl_->uploads : 0; }
std::uint64_t SimFieldTexture::uploadBytes() const { return impl_ ? impl_->uploadBytes : 0; }

} // namespace fuhglgraphics::gpu
