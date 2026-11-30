// Character pipeline, step 3 textures: procedural tileable skin/eye maps, mip chains and
// BC4 / BC5 / BC7 (mode 6) block compression. Pure CPU, deterministic per seed.

#include <fuhglgraphics/character/character_textures.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace fuhglgraphics::character {

namespace {

constexpr float kPi = 3.14159265358979f;

// --- periodic noise ---------------------------------------------------------------------

std::uint32_t hashU(std::int32_t x, std::int32_t y, std::uint32_t seed) {
    std::uint32_t h = static_cast<std::uint32_t>(x) * 0x8DA6B343u ^ static_cast<std::uint32_t>(y) * 0xD8163841u ^
                      seed * 0xCB1AB31Fu;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return h;
}

float hashF(std::int32_t x, std::int32_t y, std::uint32_t seed) {
    return static_cast<float>(hashU(x, y, seed) & 0xFFFFFFu) / static_cast<float>(0x1000000);
}

int wrapI(int i, int p) { return ((i % p) + p) % p; }

/// @brief Value noise on [0,1)^2 with integer period `p` lattice cells (tiles seamlessly).
float valueNoiseP(float x, float y, int p, std::uint32_t seed) {
    const float fx = x * static_cast<float>(p), fy = y * static_cast<float>(p);
    const int ix = static_cast<int>(std::floor(fx)), iy = static_cast<int>(std::floor(fy));
    const float tx = fx - static_cast<float>(ix), ty = fy - static_cast<float>(iy);
    const float sx = tx * tx * (3.f - 2.f * tx), sy = ty * ty * (3.f - 2.f * ty);
    const int x0 = wrapI(ix, p), x1 = wrapI(ix + 1, p), y0 = wrapI(iy, p), y1 = wrapI(iy + 1, p);
    const float a = hashF(x0, y0, seed), b = hashF(x1, y0, seed);
    const float c = hashF(x0, y1, seed), d = hashF(x1, y1, seed);
    return (a + (b - a) * sx) + ((c + (d - c) * sx) - (a + (b - a) * sx)) * sy;
}

float fbmP(float x, float y, int p, int octaves, std::uint32_t seed) {
    float s = 0.f, amp = 0.5f, norm = 0.f;
    for (int o = 0; o < octaves; ++o) {
        s += amp * valueNoiseP(x, y, p << o, seed + 101u * static_cast<std::uint32_t>(o));
        norm += amp;
        amp *= 0.5f;
    }
    return s / norm;
}

/// @brief Periodic Worley F1 (cell units) on an n x n jittered grid; `cellRnd` = random of
/// the nearest cell.
float worleyP(float x, float y, int n, std::uint32_t seed, float& cellRnd) {
    const float fx = x * static_cast<float>(n), fy = y * static_cast<float>(n);
    const int ix = static_cast<int>(std::floor(fx)), iy = static_cast<int>(std::floor(fy));
    float best = 1e9f;
    cellRnd = 0.f;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            const int cx = wrapI(ix + dx, n), cy = wrapI(iy + dy, n);
            const float px = static_cast<float>(ix + dx) + 0.1f + 0.8f * hashF(cx, cy, seed);
            const float py = static_cast<float>(iy + dy) + 0.1f + 0.8f * hashF(cx, cy, seed ^ 0x5bd1e995u);
            const float d = std::sqrt((px - fx) * (px - fx) + (py - fy) * (py - fy));
            if (d < best) {
                best = d;
                cellRnd = hashF(cx, cy, seed ^ 0x27d4eb2fu);
            }
        }
    return best;
}

/// @brief Height field (wrapping) -> 2-channel encoded normal map.
TextureImage heightToNormal(const std::vector<float>& h, std::uint32_t size, float slopeScale) {
    TextureImage img;
    img.width = img.height = size;
    img.channels = 2;
    img.texels.resize(static_cast<std::size_t>(size) * size * 2u);
    const auto H = [&](int x, int y) {
        return h[static_cast<std::size_t>(wrapI(y, static_cast<int>(size))) * size +
                 static_cast<std::size_t>(wrapI(x, static_cast<int>(size)))];
    };
    for (std::uint32_t y = 0; y < size; ++y)
        for (std::uint32_t x = 0; x < size; ++x) {
            const int xi = static_cast<int>(x), yi = static_cast<int>(y);
            const float dx = 0.5f * (H(xi + 1, yi) - H(xi - 1, yi)) * slopeScale;
            const float dy = 0.5f * (H(xi, yi + 1) - H(xi, yi - 1)) * slopeScale;
            const float inv = 1.f / std::sqrt(dx * dx + dy * dy + 1.f);
            img.at(x, y, 0) = 0.5f + 0.5f * (-dx * inv);
            img.at(x, y, 1) = 0.5f + 0.5f * (-dy * inv);
        }
    return img;
}

float smooth01(float e0, float e1, float x) {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

float toSrgb(float c) {
    c = std::clamp(c, 0.f, 1.f);
    return c <= 0.0031308f ? 12.92f * c : 1.055f * std::pow(c, 1.f / 2.4f) - 0.055f;
}

std::uint8_t q8(float v) { return static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.f, 1.f) * 255.f)); }

// --- bit writer/reader (LSB first, 128-bit blocks) --------------------------------------

struct Bits128 {
    std::array<std::uint8_t, 16> b{};
    int pos = 0;
    void put(std::uint32_t v, int n) {
        for (int i = 0; i < n; ++i, ++pos)
            if ((v >> i) & 1u) b[static_cast<std::size_t>(pos >> 3)] |= static_cast<std::uint8_t>(1u << (pos & 7));
    }
    std::uint32_t get(int n) {
        std::uint32_t v = 0;
        for (int i = 0; i < n; ++i, ++pos)
            v |= static_cast<std::uint32_t>((b[static_cast<std::size_t>(pos >> 3)] >> (pos & 7)) & 1u) << i;
        return v;
    }
};

/// @brief Fetches a 4x4 block (clamped at the edges) of channel values scaled to 0..255.
void fetchBlock(const TextureImage& img, std::uint32_t bx, std::uint32_t by, std::uint32_t ch, float out[16]) {
    for (std::uint32_t j = 0; j < 4; ++j)
        for (std::uint32_t i = 0; i < 4; ++i) {
            const std::uint32_t x = std::min(img.width - 1u, bx * 4u + i), y = std::min(img.height - 1u, by * 4u + j);
            out[j * 4 + i] = ch < img.channels ? img.at(x, y, ch) * 255.f : 0.f;
        }
}

void encodeBC4Block(const float v[16], std::uint8_t out[8]) {
    float mn = 255.f, mx = 0.f;
    for (int i = 0; i < 16; ++i) { mn = std::min(mn, v[i]); mx = std::max(mx, v[i]); }
    int r0 = static_cast<int>(std::lround(mx)), r1 = static_cast<int>(std::lround(mn));
    out[0] = static_cast<std::uint8_t>(r0);
    out[1] = static_cast<std::uint8_t>(r1);
    float pal[8];
    pal[0] = static_cast<float>(r0);
    pal[1] = static_cast<float>(r1);
    if (r0 > r1) {
        for (int i = 1; i <= 6; ++i) pal[i + 1] = static_cast<float>(((7 - i) * r0 + i * r1) / 7);
    } else {
        for (int i = 1; i <= 4; ++i) pal[i + 1] = static_cast<float>(((5 - i) * r0 + i * r1) / 5);
        pal[6] = 0.f;
        pal[7] = 255.f;
    }
    std::uint64_t bits = 0;
    for (int t = 0; t < 16; ++t) {
        int best = 0;
        float be = 1e30f;
        for (int k = 0; k < 8; ++k) {
            const float e = std::fabs(pal[k] - v[t]);
            if (e < be) { be = e; best = k; }
        }
        bits |= static_cast<std::uint64_t>(best) << (3 * t);
    }
    for (int i = 0; i < 6; ++i) out[2 + i] = static_cast<std::uint8_t>((bits >> (8 * i)) & 0xFFu);
}

void decodeBC4Block(const std::uint8_t in[8], float out[16]) {
    const int r0 = in[0], r1 = in[1];
    float pal[8];
    pal[0] = static_cast<float>(r0);
    pal[1] = static_cast<float>(r1);
    if (r0 > r1) {
        for (int i = 1; i <= 6; ++i) pal[i + 1] = static_cast<float>(((7 - i) * r0 + i * r1) / 7);
    } else {
        for (int i = 1; i <= 4; ++i) pal[i + 1] = static_cast<float>(((5 - i) * r0 + i * r1) / 5);
        pal[6] = 0.f;
        pal[7] = 255.f;
    }
    std::uint64_t bits = 0;
    for (int i = 0; i < 6; ++i) bits |= static_cast<std::uint64_t>(in[2 + i]) << (8 * i);
    for (int t = 0; t < 16; ++t) out[t] = pal[(bits >> (3 * t)) & 7u];
}

constexpr int kW4[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

void encodeBC7Mode6Block(const float px[16][4], std::uint8_t out[16]) {
    // principal axis of the 16 RGBA points (power iteration on the covariance)
    float mean[4] = {0.f, 0.f, 0.f, 0.f};
    for (int i = 0; i < 16; ++i)
        for (int c = 0; c < 4; ++c) mean[c] += px[i][c] / 16.f;
    float cov[4][4] = {};
    for (int i = 0; i < 16; ++i)
        for (int a = 0; a < 4; ++a)
            for (int b = 0; b < 4; ++b) cov[a][b] += (px[i][a] - mean[a]) * (px[i][b] - mean[b]);
    float axis[4] = {1.f, 1.f, 1.f, 1.f};
    for (int it = 0; it < 12; ++it) {
        float n[4] = {0.f, 0.f, 0.f, 0.f};
        for (int a = 0; a < 4; ++a)
            for (int b = 0; b < 4; ++b) n[a] += cov[a][b] * axis[b];
        const float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2] + n[3] * n[3]);
        if (l < 1e-6f) break;
        for (int a = 0; a < 4; ++a) axis[a] = n[a] / l;
    }
    {
        const float l = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2] + axis[3] * axis[3]);
        for (float& a : axis) a /= l;
    }
    float tmin = 1e30f, tmax = -1e30f;
    for (int i = 0; i < 16; ++i) {
        float t = 0.f;
        for (int c = 0; c < 4; ++c) t += (px[i][c] - mean[c]) * axis[c];
        tmin = std::min(tmin, t);
        tmax = std::max(tmax, t);
    }
    float e[2][4];
    for (int c = 0; c < 4; ++c) {
        e[0][c] = std::clamp(mean[c] + axis[c] * tmin, 0.f, 255.f);
        e[1][c] = std::clamp(mean[c] + axis[c] * tmax, 0.f, 255.f);
    }
    // 7-bit endpoints + shared p-bit per endpoint (best of p = 0 / 1)
    int q[2][4], p[2];
    for (int k = 0; k < 2; ++k) {
        float bestErr = 1e30f;
        for (int pb = 0; pb < 2; ++pb) {
            int qq[4];
            float err = 0.f;
            for (int c = 0; c < 4; ++c) {
                qq[c] = std::clamp(static_cast<int>(std::lround((e[k][c] - static_cast<float>(pb)) * 0.5f)), 0, 127);
                const float r = static_cast<float>(qq[c] * 2 + pb) - e[k][c];
                err += r * r;
            }
            if (err < bestErr) {
                bestErr = err;
                p[k] = pb;
                for (int c = 0; c < 4; ++c) q[k][c] = qq[c];
            }
        }
    }
    int idx[16];
    const auto palette = [&](int (&pal)[16][4]) {
        for (int i = 0; i < 16; ++i)
            for (int c = 0; c < 4; ++c) {
                const int a = q[0][c] * 2 + p[0], b = q[1][c] * 2 + p[1];
                pal[i][c] = ((64 - kW4[i]) * a + kW4[i] * b + 32) >> 6;
            }
    };
    int pal[16][4];
    palette(pal);
    for (int t = 0; t < 16; ++t) {
        float be = 1e30f;
        for (int i = 0; i < 16; ++i) {
            float err = 0.f;
            for (int c = 0; c < 4; ++c) {
                const float d = static_cast<float>(pal[i][c]) - px[t][c];
                err += d * d;
            }
            if (err < be) { be = err; idx[t] = i; }
        }
    }
    if (idx[0] >= 8) { // anchor index must have its MSB clear: swap endpoints
        for (int c = 0; c < 4; ++c) std::swap(q[0][c], q[1][c]);
        std::swap(p[0], p[1]);
        for (int& i : idx) i = 15 - i;
    }
    Bits128 w;
    w.put(1u << 6, 7);
    for (int c = 0; c < 4; ++c) {
        w.put(static_cast<std::uint32_t>(q[0][c]), 7);
        w.put(static_cast<std::uint32_t>(q[1][c]), 7);
    }
    w.put(static_cast<std::uint32_t>(p[0]), 1);
    w.put(static_cast<std::uint32_t>(p[1]), 1);
    for (int t = 0; t < 16; ++t) w.put(static_cast<std::uint32_t>(idx[t]), t == 0 ? 3 : 4);
    std::copy(w.b.begin(), w.b.end(), out);
}

void decodeBC7Block(const std::uint8_t in[16], float out[16][4]) {
    Bits128 r;
    std::copy(in, in + 16, r.b.begin());
    if (r.get(7) != (1u << 6)) { // only mode 6 is produced here
        for (int t = 0; t < 16; ++t) { out[t][0] = 255.f; out[t][1] = 0.f; out[t][2] = 255.f; out[t][3] = 255.f; }
        return;
    }
    int q[2][4];
    for (int c = 0; c < 4; ++c) {
        q[0][c] = static_cast<int>(r.get(7));
        q[1][c] = static_cast<int>(r.get(7));
    }
    const int p0 = static_cast<int>(r.get(1)), p1 = static_cast<int>(r.get(1));
    for (int t = 0; t < 16; ++t) {
        const int i = static_cast<int>(r.get(t == 0 ? 3 : 4));
        for (int c = 0; c < 4; ++c) {
            const int a = q[0][c] * 2 + p0, b = q[1][c] * 2 + p1;
            out[t][c] = static_cast<float>(((64 - kW4[i]) * a + kW4[i] * b + 32) >> 6);
        }
    }
}

std::uint32_t blocks(std::uint32_t n) { return (n + 3u) / 4u; }

} // namespace

std::uint64_t TexturePayload::bytes() const {
    std::uint64_t s = 0;
    for (const auto& m : mips) s += m.size();
    return s;
}

// --- generators -------------------------------------------------------------------------

TextureImage generateDetailNormalMap(std::uint32_t size, unsigned seed, float strength) {
    std::vector<float> h(static_cast<std::size_t>(size) * size);
    const int wave[3][2] = {{20, 7}, {-9, 22}, {15, -16}};
    for (std::uint32_t y = 0; y < size; ++y)
        for (std::uint32_t x = 0; x < size; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(size);
            const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(size);
            float rnd = 0.f;
            const float f1 = worleyP(u, v, 28, seed, rnd);
            const float poreR = 0.12f + 0.14f * rnd;
            float hv = -0.55f * std::exp(-(f1 / poreR) * (f1 / poreR));
            // micro relief: crossing groove families (integer wave vectors -> tileable)
            for (int k = 0; k < 3; ++k) {
                const float ph = kPi * (static_cast<float>(wave[k][0]) * u + static_cast<float>(wave[k][1]) * v);
                const float groove = 1.f - smooth01(0.f, 0.18f, std::fabs(std::sin(ph)));
                const float m = fbmP(u, v, 4, 2, seed + 17u * static_cast<std::uint32_t>(k + 1));
                hv -= 0.18f * groove * smooth01(0.35f, 0.75f, m);
            }
            hv += 0.25f * (fbmP(u, v, 16, 3, seed + 999u) - 0.5f);
            h[static_cast<std::size_t>(y) * size + x] = hv;
        }
    return heightToNormal(h, size, strength * static_cast<float>(size) * 0.012f);
}

TextureImage generateWrinkleNormalMap(std::uint32_t size, unsigned seed, float strength) {
    std::vector<float> h(static_cast<std::size_t>(size) * size, 0.f);
    constexpr int M = 5;
    for (std::uint32_t y = 0; y < size; ++y)
        for (std::uint32_t x = 0; x < size; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(size);
            const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(size);
            float hv = 0.f;
            for (int k = 0; k < M; ++k) {
                const std::uint32_t sk = seed + 31u * static_cast<std::uint32_t>(k);
                const float yk = (static_cast<float>(k) + 0.5f) / M + (0.3f / M) * (fbmP(u, 0.37f * static_cast<float>(k), 3, 2, sk) - 0.5f);
                float dy = v - yk;
                dy -= std::round(dy);
                const float depth = smooth01(0.25f, 0.7f, valueNoiseP(u, 0.5f, 2, sk + 7u));
                const float w = 0.11f / M;
                hv -= depth * std::exp(-(dy / w) * (dy / w));
            }
            h[static_cast<std::size_t>(y) * size + x] = hv;
        }
    return heightToNormal(h, size, strength * static_cast<float>(size) * 0.006f);
}

TextureImage generateIrisAlbedo(std::uint32_t size, const EyeMaterial& eye, unsigned seed) {
    TextureImage img;
    img.width = img.height = size;
    img.channels = 4;
    img.texels.resize(static_cast<std::size_t>(size) * size * 4u);
    const float pupil = std::clamp(eye.pupilRadius, 0.05f, 0.8f);
    const float rc = pupil + 0.38f * (1.f - pupil); // collarette
    const float amber[3] = {0.55f, 0.36f, 0.14f};
    const float base[3] = {eye.irisColor.x, eye.irisColor.y, eye.irisColor.z};
    for (std::uint32_t y = 0; y < size; ++y)
        for (std::uint32_t x = 0; x < size; ++x) {
            const float dx = ((static_cast<float>(x) + 0.5f) / static_cast<float>(size) - 0.5f) * 2.f;
            const float dy = ((static_cast<float>(y) + 0.5f) / static_cast<float>(size) - 0.5f) * 2.f;
            const float r = std::sqrt(dx * dx + dy * dy);
            const float a = (std::atan2(dy, dx) + kPi) / (2.f * kPi); // [0,1)
            // radial stroma fibers (periodic in the angle), stretched along the radius
            const float fib = valueNoiseP(a, r * 0.15f, 120, seed) * 0.6f + valueNoiseP(a, r * 0.4f, 260, seed + 3u) * 0.4f;
            float rnd = 0.f;
            const float crypt = worleyP(a, std::fmod(r * 0.5f, 1.f), 18, seed + 11u, rnd);
            const float inner = 1.f - smooth01(rc - 0.04f, rc + 0.04f, r);
            float c[3];
            for (int k = 0; k < 3; ++k) {
                float v = base[k] * (0.72f + 0.55f * fib);
                v = v + (amber[k] - v) * (0.45f * inner);                                     // pupillary zone
                v *= 1.f + 0.3f * std::exp(-((r - rc) / 0.035f) * ((r - rc) / 0.035f));      // collarette
                v *= 1.f - 0.35f * (1.f - smooth01(0.05f, 0.25f, crypt)) * smooth01(rc, rc + 0.1f, r); // crypts
                v *= 1.f - 0.65f * smooth01(0.8f, 1.f, r);                                     // limbal ring
                const float pup = 1.f - smooth01(pupil - 0.025f, pupil + 0.025f, r);
                v = v + (0.008f - v) * pup;
                c[k] = v;
            }
            img.at(x, y, 0) = toSrgb(c[0]);
            img.at(x, y, 1) = toSrgb(c[1]);
            img.at(x, y, 2) = toSrgb(c[2]);
            img.at(x, y, 3) = 1.f - smooth01(0.97f, 1.03f, r);
        }
    return img;
}

TextureImage generateIrisHeight(std::uint32_t size, const EyeMaterial& eye, unsigned seed) {
    TextureImage img;
    img.width = img.height = size;
    img.channels = 1;
    img.texels.resize(static_cast<std::size_t>(size) * size);
    const float pupil = std::clamp(eye.pupilRadius, 0.05f, 0.8f);
    const float rc = pupil + 0.38f * (1.f - pupil);
    for (std::uint32_t y = 0; y < size; ++y)
        for (std::uint32_t x = 0; x < size; ++x) {
            const float dx = ((static_cast<float>(x) + 0.5f) / static_cast<float>(size) - 0.5f) * 2.f;
            const float dy = ((static_cast<float>(y) + 0.5f) / static_cast<float>(size) - 0.5f) * 2.f;
            const float r = std::sqrt(dx * dx + dy * dy);
            const float a = (std::atan2(dy, dx) + kPi) / (2.f * kPi);
            float h = 0.55f + 0.3f * smooth01(pupil, 1.f, r);                          // concave toward the pupil
            h += 0.15f * std::exp(-((r - rc) / 0.05f) * ((r - rc) / 0.05f));             // collarette ridge
            h += 0.08f * (valueNoiseP(a, r * 0.2f, 120, seed) - 0.5f);                  // fibers
            h *= smooth01(pupil - 0.03f, pupil + 0.02f, r);                             // pupil hole
            h = h + (1.f - h) * smooth01(0.95f, 1.02f, r);                              // meets the limbus plane
            img.at(x, y, 0) = std::clamp(h, 0.f, 1.f);
        }
    return img;
}

// --- mips + compression -----------------------------------------------------------------

std::vector<TextureImage> buildMipChain(const TextureImage& base, bool normalMap) {
    std::vector<TextureImage> chain{base};
    while (chain.back().width > 1 || chain.back().height > 1) {
        const TextureImage& s = chain.back();
        TextureImage d;
        d.width = std::max(1u, s.width / 2u);
        d.height = std::max(1u, s.height / 2u);
        d.channels = s.channels;
        d.texels.assign(static_cast<std::size_t>(d.width) * d.height * d.channels, 0.f);
        for (std::uint32_t y = 0; y < d.height; ++y)
            for (std::uint32_t x = 0; x < d.width; ++x) {
                for (std::uint32_t c = 0; c < d.channels; ++c) {
                    float sum = 0.f;
                    for (std::uint32_t j = 0; j < 2; ++j)
                        for (std::uint32_t i = 0; i < 2; ++i)
                            sum += s.at(std::min(s.width - 1u, x * 2u + i), std::min(s.height - 1u, y * 2u + j), c);
                    d.at(x, y, c) = 0.25f * sum;
                }
                if (normalMap && d.channels >= 2) { // renormalize the averaged xy (z reconstructed)
                    float nx = d.at(x, y, 0) * 2.f - 1.f, ny = d.at(x, y, 1) * 2.f - 1.f;
                    const float l2 = nx * nx + ny * ny;
                    if (l2 > 1.f) {
                        const float inv = 1.f / std::sqrt(l2);
                        nx *= inv;
                        ny *= inv;
                    }
                    d.at(x, y, 0) = 0.5f + 0.5f * nx;
                    d.at(x, y, 1) = 0.5f + 0.5f * ny;
                }
            }
        chain.push_back(std::move(d));
    }
    return chain;
}

std::vector<std::uint8_t> encodeBC4(const TextureImage& img, std::uint32_t channel) {
    const std::uint32_t bw = blocks(img.width), bh = blocks(img.height);
    std::vector<std::uint8_t> out(static_cast<std::size_t>(bw) * bh * 8u);
    float v[16];
    for (std::uint32_t by = 0; by < bh; ++by)
        for (std::uint32_t bx = 0; bx < bw; ++bx) {
            fetchBlock(img, bx, by, channel, v);
            encodeBC4Block(v, &out[(static_cast<std::size_t>(by) * bw + bx) * 8u]);
        }
    return out;
}

std::vector<std::uint8_t> encodeBC5(const TextureImage& img) {
    const std::uint32_t bw = blocks(img.width), bh = blocks(img.height);
    std::vector<std::uint8_t> out(static_cast<std::size_t>(bw) * bh * 16u);
    float v[16];
    for (std::uint32_t by = 0; by < bh; ++by)
        for (std::uint32_t bx = 0; bx < bw; ++bx) {
            std::uint8_t* o = &out[(static_cast<std::size_t>(by) * bw + bx) * 16u];
            fetchBlock(img, bx, by, 0, v);
            encodeBC4Block(v, o);
            fetchBlock(img, bx, by, 1, v);
            encodeBC4Block(v, o + 8);
        }
    return out;
}

std::vector<std::uint8_t> encodeBC7(const TextureImage& img) {
    const std::uint32_t bw = blocks(img.width), bh = blocks(img.height);
    std::vector<std::uint8_t> out(static_cast<std::size_t>(bw) * bh * 16u);
    float ch[4][16];
    float px[16][4];
    for (std::uint32_t by = 0; by < bh; ++by)
        for (std::uint32_t bx = 0; bx < bw; ++bx) {
            for (std::uint32_t c = 0; c < 4; ++c) fetchBlock(img, bx, by, c, ch[c]);
            for (int t = 0; t < 16; ++t) {
                for (std::uint32_t c = 0; c < 3; ++c) px[t][c] = ch[c][t];
                px[t][3] = img.channels >= 4 ? ch[3][t] : 255.f;
            }
            encodeBC7Mode6Block(px, &out[(static_cast<std::size_t>(by) * bw + bx) * 16u]);
        }
    return out;
}

TextureImage decodeBC4(const std::vector<std::uint8_t>& data, std::uint32_t w, std::uint32_t h) {
    TextureImage img;
    img.width = w; img.height = h; img.channels = 1;
    img.texels.assign(static_cast<std::size_t>(w) * h, 0.f);
    const std::uint32_t bw = blocks(w), bh = blocks(h);
    float v[16];
    for (std::uint32_t by = 0; by < bh; ++by)
        for (std::uint32_t bx = 0; bx < bw; ++bx) {
            decodeBC4Block(&data[(static_cast<std::size_t>(by) * bw + bx) * 8u], v);
            for (std::uint32_t j = 0; j < 4; ++j)
                for (std::uint32_t i = 0; i < 4; ++i)
                    if (bx * 4 + i < w && by * 4 + j < h) img.at(bx * 4 + i, by * 4 + j, 0) = v[j * 4 + i] / 255.f;
        }
    return img;
}

TextureImage decodeBC5(const std::vector<std::uint8_t>& data, std::uint32_t w, std::uint32_t h) {
    TextureImage img;
    img.width = w; img.height = h; img.channels = 2;
    img.texels.assign(static_cast<std::size_t>(w) * h * 2u, 0.f);
    const std::uint32_t bw = blocks(w), bh = blocks(h);
    float r[16], g[16];
    for (std::uint32_t by = 0; by < bh; ++by)
        for (std::uint32_t bx = 0; bx < bw; ++bx) {
            const std::uint8_t* b = &data[(static_cast<std::size_t>(by) * bw + bx) * 16u];
            decodeBC4Block(b, r);
            decodeBC4Block(b + 8, g);
            for (std::uint32_t j = 0; j < 4; ++j)
                for (std::uint32_t i = 0; i < 4; ++i)
                    if (bx * 4 + i < w && by * 4 + j < h) {
                        img.at(bx * 4 + i, by * 4 + j, 0) = r[j * 4 + i] / 255.f;
                        img.at(bx * 4 + i, by * 4 + j, 1) = g[j * 4 + i] / 255.f;
                    }
        }
    return img;
}

TextureImage decodeBC7(const std::vector<std::uint8_t>& data, std::uint32_t w, std::uint32_t h) {
    TextureImage img;
    img.width = w; img.height = h; img.channels = 4;
    img.texels.assign(static_cast<std::size_t>(w) * h * 4u, 0.f);
    const std::uint32_t bw = blocks(w), bh = blocks(h);
    float px[16][4];
    for (std::uint32_t by = 0; by < bh; ++by)
        for (std::uint32_t bx = 0; bx < bw; ++bx) {
            decodeBC7Block(&data[(static_cast<std::size_t>(by) * bw + bx) * 16u], px);
            for (std::uint32_t j = 0; j < 4; ++j)
                for (std::uint32_t i = 0; i < 4; ++i)
                    if (bx * 4 + i < w && by * 4 + j < h)
                        for (std::uint32_t c = 0; c < 4; ++c) img.at(bx * 4 + i, by * 4 + j, c) = px[j * 4 + i][c] / 255.f;
        }
    return img;
}

float psnr(const TextureImage& a, const TextureImage& b, std::uint32_t channels) {
    double se = 0.0;
    std::size_t n = 0;
    for (std::uint32_t y = 0; y < std::min(a.height, b.height); ++y)
        for (std::uint32_t x = 0; x < std::min(a.width, b.width); ++x)
            for (std::uint32_t c = 0; c < channels && c < a.channels && c < b.channels; ++c) {
                const double d = (a.at(x, y, c) - b.at(x, y, c)) * 255.0;
                se += d * d;
                ++n;
            }
    if (n == 0) return 0.f;
    const double mse = se / static_cast<double>(n);
    return mse <= 1e-12 ? 99.f : static_cast<float>(10.0 * std::log10(255.0 * 255.0 / mse));
}

TexturePayload compressTexture(const TextureImage& base, MaterialSlot slot, TextureFormat format, bool normalMap,
                               const std::string& key, float tiling) {
    TexturePayload p;
    p.desc.slot = slot;
    p.desc.format = format;
    p.desc.width = base.width;
    p.desc.height = base.height;
    p.desc.tiling = tiling;
    p.desc.streamingKey = key;
    const std::vector<TextureImage> chain = buildMipChain(base, normalMap);
    p.desc.mipCount = static_cast<std::uint8_t>(chain.size());
    for (const TextureImage& m : chain) {
        switch (format) {
            case TextureFormat::BC4: p.mips.push_back(encodeBC4(m, 0)); break;
            case TextureFormat::BC5: p.mips.push_back(encodeBC5(m)); break;
            case TextureFormat::BC7:
            case TextureFormat::BC7_sRGB: p.mips.push_back(encodeBC7(m)); break;
            case TextureFormat::RGBA8:
            case TextureFormat::RGBA8_sRGB: {
                std::vector<std::uint8_t> raw(static_cast<std::size_t>(m.width) * m.height * 4u, 0);
                for (std::uint32_t y = 0; y < m.height; ++y)
                    for (std::uint32_t x = 0; x < m.width; ++x)
                        for (std::uint32_t c = 0; c < 4; ++c)
                            raw[(static_cast<std::size_t>(y) * m.width + x) * 4u + c] =
                                c < m.channels ? q8(m.at(x, y, c)) : (c == 3 ? 255 : 0);
                p.mips.push_back(std::move(raw));
                break;
            }
        }
    }
    return p;
}

std::vector<TexturePayload> bakeCharacterTextures(const CharacterAsset& a) {
    std::vector<TexturePayload> out;
    for (const TextureDesc& d : a.materials.textures) {
        const std::uint32_t s = std::max(4u, d.width);
        switch (d.slot) {
            case MaterialSlot::DetailNormal:
                out.push_back(compressTexture(generateDetailNormalMap(s, a.seed), d.slot, d.format, true, d.streamingKey, d.tiling));
                break;
            case MaterialSlot::WrinkleNormal:
                out.push_back(compressTexture(generateWrinkleNormalMap(s, a.seed), d.slot, d.format, true, d.streamingKey, d.tiling));
                break;
            case MaterialSlot::IrisAlbedo:
                out.push_back(compressTexture(generateIrisAlbedo(s, a.materials.eye, a.seed), d.slot, d.format, false, d.streamingKey, d.tiling));
                break;
            case MaterialSlot::IrisHeight:
                out.push_back(compressTexture(generateIrisHeight(s, a.materials.eye, a.seed), d.slot, d.format, false, d.streamingKey, d.tiling));
                break;
            default: break; // authored-only slots
        }
    }
    return out;
}

} // namespace fuhglgraphics::character
