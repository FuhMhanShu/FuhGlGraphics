// Procedural modern street and allotment assets (see street_assets.hpp). Every generator
// writes into one MeshBuilder per material slot; seeded variation comes from a hash of
// (seed, salt) only, so equal parameters give identical meshes on every platform.

#include <fuhglgraphics/procedural/street_assets.hpp>

#include <fuhgl/render/text.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace fuhglgraphics::procedural {

using fuhgl::math::Mat4;
using fuhgl::math::Vec3;
using fuhgl::math::Vec4;
namespace fm = fuhgl::math;
using LK = StreetLightHint::Kind;

std::size_t StreetAsset::vertexCount() const {
    std::size_t n = 0;
    for (const auto& s : slots) n += s.vertices.size() / 11;
    return n;
}

void appendStreetAsset(StreetAsset& dst, const StreetAsset& src, const Mat4& xf) {
    for (int i = 0; i < kStreetSlotCount; ++i) {
        if (src.slots[i].vertices.empty()) continue;
        MeshBuilder b;
        b.data = std::move(dst.slots[i]);
        b.transform = xf;
        b.append(src.slots[i]);
        dst.slots[i] = std::move(b.data);
    }
    for (StreetLightHint h : src.lights) {
        const Vec4 p = xf * Vec4{h.position, 1.f};
        const Vec4 d = xf * Vec4{h.direction, 0.f};
        h.position = {p.x, p.y, p.z};
        h.direction = fm::normalize(Vec3{d.x, d.y, d.z});
        dst.lights.push_back(h);
    }
}

namespace {

std::uint32_t hash32(std::uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
    return x;
}
float rnd(unsigned seed, unsigned salt) { return static_cast<float>(hash32(seed * 0x9E3779B9u + salt * 0x85EBCA6Bu) >> 8) / 16777216.f; }
Vec3 mixc(const Vec3& a, const Vec3& b, float t) { return a + (b - a) * t; }

/// one builder per slot + light hints; transform applies to all slots
struct Kit {
    MeshBuilder b[kStreetSlotCount];
    std::vector<StreetLightHint> lights;
    MeshBuilder& operator[](StreetSlot s) { return b[static_cast<int>(s)]; }
    void setTransform(const Mat4& m) {
        for (MeshBuilder& x : b) x.transform = m;
    }
    void light(LK kind, const Vec3& pos, const Vec3& dir, const Vec3& color) {
        const Mat4& m = b[0].transform;
        const Vec4 p = m * Vec4{pos, 1.f}, d = m * Vec4{dir, 0.f};
        lights.push_back({kind, {p.x, p.y, p.z}, fm::normalize(Vec3{d.x, d.y, d.z}), color});
    }
    StreetAsset finish() {
        StreetAsset a;
        for (int i = 0; i < kStreetSlotCount; ++i) a.slots[i] = std::move(b[i].data);
        a.lights = std::move(lights);
        return a;
    }
};

Mat4 hingeY(const Vec3& pivot, float angle) { return fm::translate(pivot) * fm::rotateY(angle) * fm::translate(pivot * -1.f); }

} // namespace

// =========================================================================================
// Cars: +z = front, x = width, origin = ground center
// =========================================================================================
StreetAsset generateCar(const CarParams& p) {
    Kit k;
    float L = 4.2f, W = 1.78f, hb = 0.72f, cabL = 2.1f, cabH = 0.58f, cabOff = -0.25f;
    switch (p.body) {
        case CarBody::Hatchback: L = 4.05f; cabL = 2.2f; cabOff = -0.45f; break;
        case CarBody::Sedan: L = 4.6f; cabL = 2.25f; cabOff = -0.15f; break;
        case CarBody::Estate: L = 4.7f; cabL = 2.9f; cabOff = -0.55f; break;
        case CarBody::Compact: L = 3.55f; W = 1.5f; hb = 0.62f; cabL = 1.75f; cabH = 0.55f; cabOff = -0.2f; break;
        case CarBody::Van: L = 4.9f; W = 1.9f; hb = 1.0f; cabL = 3.4f; cabH = 0.9f; cabOff = -0.55f; break;
    }
    L *= 0.97f + 0.06f * rnd(p.seed, 1);
    const float crumple = std::clamp(p.crumple, 0.f, 0.8f);
    const float clr = 0.28f, fz = L * 0.5f - crumple, rz = -L * 0.5f, hw = W * 0.5f;
    const bool square = p.body == CarBody::Estate || p.body == CarBody::Van;
    const Vec3 paint = p.burnt ? Vec3{0.07f, 0.06f, 0.055f} : (p.police ? Vec3{0.9f, 0.9f, 0.92f} : p.color);
    MeshBuilder& P = k[StreetSlot::Paint];
    MeshBuilder& G = k[StreetSlot::Glass];
    MeshBuilder& R = k[StreetSlot::Rubber];
    MeshBuilder& C = k[StreetSlot::Chrome];
    // lower body with a tapered nose (crushed when crashed) and a slightly raised tail
    {
        const float y0 = clr, y1 = clr + hb;
        const Vec3 c[8] = {{-hw, y0, rz}, {hw, y0, rz}, {hw, y0, fz}, {-hw, y0, fz},
                           {-hw, y1, rz + 0.08f}, {hw, y1, rz + 0.08f},
                           {hw * 0.97f, y1 - 0.12f - crumple * 0.3f, fz - 0.15f}, {-hw * 0.97f, y1 - 0.12f - crumple * 0.3f, fz - 0.15f}};
        P.hexa(c, paint);
        // wheel-arch shadows: dark flares around the wheels
        const float wz = L * 0.5f - 0.78f;
        for (float sx : {-1.f, 1.f})
            for (float sz : {-1.f, 1.f}) R.box({sx * (hw + 0.005f), clr + 0.12f, sz * wz}, {0.01f, 0.16f, 0.42f}, {0.03f, 0.03f, 0.03f});
    }
    // greenhouse (glass) with roof slab and pillars
    const float y0 = clr + hb, y1 = y0 + cabH;
    const float c0 = cabOff - cabL * 0.5f, c1 = cabOff + cabL * 0.5f;
    const float tw = hw * 0.86f, rear = c0 + (square ? 0.08f : 0.35f), front = c1 - 0.6f;
    {
        const Vec3 c[8] = {{-hw * 0.95f, y0, c0}, {hw * 0.95f, y0, c0}, {hw * 0.95f, y0, c1}, {-hw * 0.95f, y0, c1},
                           {-tw, y1, rear}, {tw, y1, rear}, {tw, y1, front}, {-tw, y1, front}};
        if (p.burnt) R.hexa(c, {0.03f, 0.03f, 0.03f});
        else G.hexa(c, {0.6f, 0.65f, 0.7f});
        P.box({0.f, y1 + 0.025f, (rear + front) * 0.5f}, {tw + 0.02f, 0.03f, (front - rear) * 0.5f + 0.03f}, paint);
        for (float sx : {-1.f, 1.f}) {
            P.box({sx * hw * 0.9f, (y0 + y1) * 0.5f, cabOff}, {0.05f, cabH * 0.5f, 0.06f}, paint);   // B pillar
            P.box({sx * hw * 0.9f, (y0 + y1) * 0.5f, rear + 0.05f}, {0.05f, cabH * 0.5f, 0.07f}, paint); // C pillar
        }
        if (p.roofRack)
            for (float sx : {-0.6f, 0.6f}) C.box({sx * tw, y1 + 0.09f, (rear + front) * 0.5f}, {0.025f, 0.03f, (front - rear) * 0.45f}, {0.2f, 0.2f, 0.2f});
    }
    // open doors (hinge at the front edge of the door)
    for (int side = 0; side < 2; ++side) {
        const float ang = side == 0 ? p.driverDoor : p.passengerDoor;
        if (ang <= 0.f) continue;
        const float sx = side == 0 ? -1.f : 1.f;
        const float hz = cabOff + 0.35f;
        const Mat4 keep = P.transform;
        const Mat4 door = keep * hingeY({sx * hw, 0.f, hz}, sx < 0.f ? -ang : ang);
        P.transform = door;
        P.box({sx * (hw + 0.04f), clr + hb * 0.55f, hz - 0.55f}, {0.04f, hb * 0.45f, 0.55f}, paint);
        P.transform = keep;
        if (!p.burnt) {
            G.transform = door;
            G.box({sx * (hw + 0.03f), clr + hb + 0.25f, hz - 0.5f}, {0.02f, 0.24f, 0.48f}, {0.6f, 0.65f, 0.7f});
            G.transform = keep;
        }
    }
    // bumpers, plates, grille, mirrors, lights
    const Vec3 plastic{0.05f, 0.05f, 0.055f};
    R.box({0.f, clr + 0.12f, fz + 0.05f}, {hw * 0.98f, 0.11f, 0.08f}, plastic);
    R.box({0.f, clr + 0.12f, rz - 0.05f}, {hw * 0.98f, 0.11f, 0.08f}, plastic);
    R.box({0.f, clr + hb - 0.33f - crumple * 0.25f, fz + 0.005f}, {hw * 0.45f, 0.07f, 0.02f}, {0.08f, 0.08f, 0.09f}); // grille
    C.box({0.f, clr + 0.33f, fz + 0.01f}, {0.26f, 0.06f, 0.02f}, {0.85f, 0.85f, 0.85f});
    C.box({0.f, clr + 0.33f, rz - 0.01f}, {0.26f, 0.06f, 0.02f}, {0.85f, 0.85f, 0.85f});
    if (!p.burnt) {
        for (float sx : {-1.f, 1.f}) {
            const Vec3 hl{sx * (hw - 0.25f), clr + hb - 0.2f - crumple * 0.3f, fz - 0.06f};
            k[StreetSlot::HeadLight].box(hl, {0.17f, 0.06f, 0.06f}, {0.9f, 0.9f, 0.85f});
            k.light(LK::Headlight, hl + Vec3{0.f, 0.f, 0.1f}, fm::normalize(Vec3{0.f, -0.1f, 1.f}), {1.f, 0.95f, 0.85f});
            k[StreetSlot::TailLight].box({sx * (hw - 0.18f), clr + hb - 0.15f, rz + 0.02f}, {0.13f, 0.07f, 0.04f}, {0.6f, 0.05f, 0.04f});
            // turn signals front + rear (hazard)
            const Vec3 fs{sx * (hw - 0.04f), clr + hb - 0.22f - crumple * 0.3f, fz - 0.1f};
            k[StreetSlot::Signal].box(fs, {0.04f, 0.04f, 0.06f}, {1.f, 0.55f, 0.1f});
            k[StreetSlot::Signal].box({sx * (hw - 0.04f), clr + hb - 0.28f, rz + 0.05f}, {0.04f, 0.04f, 0.05f}, {1.f, 0.55f, 0.1f});
            k.light(LK::Hazard, fs + Vec3{sx * 0.1f, 0.f, 0.f}, {0.f, 0.f, 1.f}, {1.f, 0.45f, 0.05f});
            P.box({sx * (hw + 0.08f), clr + hb + 0.12f, cabOff + cabL * 0.5f - 0.1f}, {0.07f, 0.05f, 0.04f}, paint); // mirror
            C.box({sx * (hw + 0.01f), clr + hb * 0.62f, cabOff - 0.15f}, {0.012f, 0.015f, 0.09f}, {0.7f, 0.7f, 0.7f}); // handle
        }
    }
    // police livery and light bar
    if (p.police && !p.burnt) {
        for (float sx : {-1.f, 1.f}) P.box({sx * (hw + 0.006f), clr + hb * 0.5f, 0.f}, {0.006f, 0.1f, L * 0.45f}, {0.05f, 0.18f, 0.55f});
        P.box({0.f, clr + hb - 0.02f, fz * 0.6f}, {hw * 0.9f, 0.012f, 0.4f}, {0.05f, 0.18f, 0.55f}); // hood stripe
        C.box({0.f, y1 + 0.08f, cabOff}, {0.58f, 0.05f, 0.14f}, {0.2f, 0.2f, 0.22f});
        for (float sx : {-0.3f, 0.3f}) k[StreetSlot::Beacon].box({sx, y1 + 0.17f, cabOff}, {0.2f, 0.06f, 0.12f}, {0.2f, 0.35f, 1.f});
        k.light(LK::Beacon, {0.f, y1 + 0.4f, cabOff}, {0.f, 1.f, 0.f}, {0.15f, 0.3f, 1.f});
    }
    // wheels: tyres + rims (burnt: bare steel rims, the car sits lower)
    const float wr = 0.32f, wz = L * 0.5f - 0.78f;
    for (float sx : {-1.f, 1.f})
        for (float sz : {-1.f, 1.f}) {
            const Vec3 c{sx * (hw - 0.12f), wr, sz * wz};
            if (p.burnt) {
                R.cylinder(c - Vec3{0.1f, 0.f, 0.f}, c + Vec3{0.1f, 0.f, 0.f}, 0.22f, 0.22f, 10, {0.14f, 0.09f, 0.06f});
            } else {
                R.cylinder(c - Vec3{0.11f, 0.f, 0.f}, c + Vec3{0.11f, 0.f, 0.f}, wr, wr, 16, {0.025f, 0.025f, 0.025f});
                C.cylinder(c + Vec3{sx * 0.1f, 0.f, 0.f}, c + Vec3{sx * 0.115f, 0.f, 0.f}, 0.19f, 0.19f, 12, {0.55f, 0.56f, 0.58f});
                R.cylinder(c + Vec3{sx * 0.116f, 0.f, 0.f}, c + Vec3{sx * 0.12f, 0.f, 0.f}, 0.06f, 0.06f, 8, {0.1f, 0.1f, 0.1f});
            }
        }
    if (p.burnt) { // rust streaks and molten plastic under the shell
        P.box({0.f, clr + 0.01f, 0.f}, {hw * 0.9f, 0.01f, L * 0.4f}, {0.02f, 0.02f, 0.02f});
        for (int i = 0; i < 6; ++i)
            P.box({(rnd(p.seed, 10 + i) - 0.5f) * W * 0.9f, clr + hb * (0.3f + 0.6f * rnd(p.seed, 20 + i)), (rnd(p.seed, 30 + i) - 0.5f) * L * 0.8f},
                  {0.012f + (i % 2 ? hw : 0.f), 0.08f, i % 2 ? 0.15f : 0.3f}, {0.28f, 0.13f, 0.06f});
    }
    return k.finish();
}

// =========================================================================================
// Street furniture
// =========================================================================================
StreetAsset generateStreetLamp(const StreetLampParams& p) {
    Kit k;
    k.setTransform(fm::rotateZ(p.tilt));
    MeshBuilder& M = k[StreetSlot::Metal];
    const Vec3 pole{0.35f, 0.37f, 0.38f};
    M.cylinder({0.f, 0.f, 0.f}, {0.f, 0.6f, 0.f}, 0.12f, 0.1f, 12, pole);
    M.cylinder({0.f, 0.58f, 0.f}, {0.f, 0.64f, 0.f}, 0.115f, 0.115f, 12, {0.3f, 0.3f, 0.3f}); // door ring
    M.box({0.f, 0.35f, 0.1f}, {0.05f, 0.12f, 0.012f}, {0.3f, 0.32f, 0.33f});                   // service hatch
    M.cylinder({0.f, 0.6f, 0.f}, {0.f, p.height, 0.f}, 0.075f, 0.055f, 10, pole);
    const float h = p.height;
    M.cylinder({0.f, h - 0.1f, 0.f}, {-p.arm * 0.85f, h + 0.15f, 0.f}, 0.045f, 0.04f, 8, pole);
    M.box({-p.arm, h + 0.13f, 0.f}, {0.36f, 0.07f, 0.16f}, {0.25f, 0.26f, 0.27f});
    M.box({-p.arm + 0.1f, h + 0.21f, 0.f}, {0.2f, 0.02f, 0.1f}, {0.25f, 0.26f, 0.27f});
    // a few pasted stickers and a missing-cat poster on the pole
    k[StreetSlot::Paint].box({0.f, 1.55f, 0.072f}, {0.06f, 0.09f, 0.004f}, {0.85f, 0.85f, 0.8f});
    k[StreetSlot::Paint].box({0.05f, 1.3f, 0.07f}, {0.025f, 0.025f, 0.004f}, {0.8f, 0.15f, 0.1f});
    if (!p.broken) {
        k[StreetSlot::LampGlow].box({-p.arm, h + 0.055f, 0.f}, {0.3f, 0.012f, 0.12f}, {1.f, 1.f, 1.f});
        k.light(LK::Lamp, {-p.arm, h - 0.15f, 0.f}, {0.f, -1.f, 0.f}, {1.f, 0.72f, 0.42f});
    } else {
        k[StreetSlot::Rubber].box({-p.arm, h + 0.055f, 0.f}, {0.3f, 0.012f, 0.12f}, {0.05f, 0.05f, 0.05f});
    }
    return k.finish();
}

StreetAsset generateBusShelter(unsigned seed) {
    Kit k;
    MeshBuilder& M = k[StreetSlot::Metal];
    const Vec3 frame{0.3f, 0.32f, 0.33f};
    for (float z : {-1.9f, 1.9f})
        for (float x : {-0.55f, 0.55f}) M.post(x, z, 0.f, 2.35f, 0.04f, 0.04f, frame);
    M.box({0.f, 2.4f, 0.f}, {0.78f, 0.05f, 2.08f}, {0.32f, 0.34f, 0.35f});
    k[StreetSlot::Glass].box({0.56f, 1.25f, 0.f}, {0.012f, 1.05f, 1.88f}, {0.7f, 0.75f, 0.78f});
    k[StreetSlot::Glass].box({0.f, 1.25f, 1.9f}, {0.55f, 1.05f, 0.012f}, {0.7f, 0.75f, 0.78f});
    // advertising panel on the side, poster in seeded colors
    k[StreetSlot::Paint].box({0.f, 1.3f, 1.88f}, {0.45f, 0.65f, 0.02f},
                             mixc(Vec3{0.8f, 0.3f, 0.1f}, Vec3{0.1f, 0.4f, 0.7f}, rnd(seed, 1)));
    k[StreetSlot::Wood].box({0.32f, 0.47f, 0.f}, {0.2f, 0.03f, 1.2f}, {0.4f, 0.26f, 0.14f});
    for (float z : {-1.1f, 1.1f}) M.post(0.32f, z, 0.f, 0.45f, 0.03f, 0.03f, {0.2f, 0.2f, 0.2f});
    M.cylinder({0.2f, 0.f, -2.6f}, {0.2f, 0.8f, -2.6f}, 0.22f, 0.24f, 12, {0.12f, 0.3f, 0.2f}); // bin
    // stop pole: round sign (Textured) + timetable box
    M.cylinder({-0.5f, 0.f, -2.4f}, {-0.5f, 2.65f, -2.4f}, 0.035f, 0.035f, 8, {0.55f, 0.55f, 0.55f});
    k[StreetSlot::Textured].disc({-0.5f, 2.85f, -2.34f}, {0.f, 0.f, 1.f}, {0.f, 1.f, 0.f}, 0.24f, 24, {1.f, 1.f, 1.f});
    k[StreetSlot::Textured].disc({-0.5f, 2.85f, -2.46f}, {0.f, 0.f, -1.f}, {0.f, 1.f, 0.f}, 0.24f, 24, {1.f, 1.f, 1.f});
    M.box({-0.5f, 2.2f, -2.4f}, {0.22f, 0.15f, 0.02f}, {0.9f, 0.9f, 0.88f});
    // night lighting inside the shelter roof
    k[StreetSlot::LampGlow].box({0.f, 2.34f, 0.f}, {0.08f, 0.01f, 1.2f}, {1.f, 1.f, 1.f});
    k.light(LK::Lamp, {0.f, 2.2f, 0.f}, {0.f, -1.f, 0.f}, {0.85f, 0.9f, 1.f});
    return k.finish();
}

StreetAsset generateSignPost(float width, float height, int shape, float postHeight, bool twoSided) {
    Kit k;
    MeshBuilder& M = k[StreetSlot::Metal];
    MeshBuilder& T = k[StreetSlot::Textured];
    const float top = postHeight + (shape == 0 ? height : width) * 0.5f;
    M.cylinder({0.f, 0.f, 0.f}, {0.f, top + 0.05f, 0.f}, 0.032f, 0.032f, 8, {0.55f, 0.55f, 0.57f});
    M.cylinder({0.f, top + 0.05f, 0.f}, {0.f, top + 0.08f, 0.f}, 0.034f, 0.f, 8, {0.4f, 0.4f, 0.4f});
    const float zf = 0.045f;
    const Vec3 c{0.f, postHeight, 0.f};
    if (shape == 1) {
        T.disc(c + Vec3{0.f, 0.f, zf}, {0.f, 0.f, 1.f}, {0.f, 1.f, 0.f}, width * 0.5f, 32, {1.f, 1.f, 1.f});
        if (twoSided) T.disc(c + Vec3{0.f, 0.f, zf - 0.012f}, {0.f, 0.f, -1.f}, {0.f, 1.f, 0.f}, width * 0.5f, 32, {1.f, 1.f, 1.f});
        else M.disc(c + Vec3{0.f, 0.f, zf - 0.012f}, {0.f, 0.f, -1.f}, {0.f, 1.f, 0.f}, width * 0.5f, 32, {0.6f, 0.6f, 0.6f});
    } else if (shape == 2) {
        const float h = width * 0.866f;
        const Vec3 a = c + Vec3{-width * 0.5f, -h / 3.f, zf}, b = c + Vec3{width * 0.5f, -h / 3.f, zf}, t = c + Vec3{0.f, h * 2.f / 3.f, zf};
        const unsigned o = T.vertexCount();
        T.vertex(a, {0.f, 0.f, 1.f}, {1.f, 1.f, 1.f}, 0.f, 0.f);
        T.vertex(b, {0.f, 0.f, 1.f}, {1.f, 1.f, 1.f}, 1.f, 0.f);
        T.vertex(t, {0.f, 0.f, 1.f}, {1.f, 1.f, 1.f}, 0.5f, 1.f);
        T.data.indices.insert(T.data.indices.end(), {o, o + 1, o + 2});
        const unsigned q = M.vertexCount();
        const Vec3 off{0.f, 0.f, -0.012f};
        M.vertex(a + off, {0.f, 0.f, -1.f}, {0.6f, 0.6f, 0.6f}, 0.f, 0.f);
        M.vertex(b + off, {0.f, 0.f, -1.f}, {0.6f, 0.6f, 0.6f}, 1.f, 0.f);
        M.vertex(t + off, {0.f, 0.f, -1.f}, {0.6f, 0.6f, 0.6f}, 0.5f, 1.f);
        M.data.indices.insert(M.data.indices.end(), {q, q + 2, q + 1});
    } else {
        const float w = width * 0.5f, h = height * 0.5f;
        T.quadUV(c + Vec3{-w, -h, zf}, c + Vec3{w, -h, zf}, c + Vec3{w, h, zf}, c + Vec3{-w, h, zf}, {1.f, 1.f, 1.f}, 0.f, 0.f, 1.f, 1.f);
        if (twoSided)
            T.quadUV(c + Vec3{w, -h, zf - 0.02f}, c + Vec3{-w, -h, zf - 0.02f}, c + Vec3{-w, h, zf - 0.02f}, c + Vec3{w, h, zf - 0.02f},
                     {1.f, 1.f, 1.f}, 0.f, 0.f, 1.f, 1.f);
        M.box(c + Vec3{0.f, 0.f, zf - 0.01f}, {w + 0.012f, h + 0.012f, 0.008f}, {0.8f, 0.8f, 0.8f});
    }
    return k.finish();
}

StreetAsset generateAdvertisingPillar(unsigned seed) {
    Kit k;
    const float r = 0.62f, h = 2.7f;
    k[StreetSlot::Metal].cylinder({0.f, 0.f, 0.f}, {0.f, 0.25f, 0.f}, r + 0.08f, r + 0.05f, 24, {0.22f, 0.24f, 0.22f});
    // posters: 24 columns x 3 rows of seeded paper colors, each sheet slightly proud
    MeshBuilder& P = k[StreetSlot::Paint];
    const Vec3 palette[] = {{0.85f, 0.8f, 0.7f}, {0.8f, 0.2f, 0.12f}, {0.15f, 0.3f, 0.6f}, {0.9f, 0.75f, 0.1f},
                            {0.1f, 0.1f, 0.12f}, {0.2f, 0.55f, 0.3f}, {0.9f, 0.9f, 0.88f}, {0.6f, 0.3f, 0.6f}};
    const int segs = 24, rows = 3;
    for (int row = 0; row < rows; ++row)
        for (int s = 0; s < segs; ++s) {
            const int poster = (s / 3) + row * 8;
            const Vec3 col = palette[hash32(seed * 31u + static_cast<unsigned>(poster)) % 8] *
                             (0.85f + 0.2f * rnd(seed, 100 + static_cast<unsigned>(s + row * segs)));
            const float a0 = 6.2831853f * s / segs, a1 = 6.2831853f * (s + 1) / segs;
            const float y0 = 0.3f + row * (h - 0.4f) / rows, y1 = y0 + (h - 0.4f) / rows - 0.02f;
            const Vec3 p0{std::cos(a0) * r, y0, std::sin(a0) * r}, p1{std::cos(a1) * r, y0, std::sin(a1) * r};
            P.quadOut(p0, p1, p1 + Vec3{0.f, y1 - y0, 0.f}, p0 + Vec3{0.f, y1 - y0, 0.f}, col, {0.f, (y0 + y1) * 0.5f, 0.f});
        }
    k[StreetSlot::Metal].cylinder({0.f, h - 0.1f, 0.f}, {0.f, h + 0.05f, 0.f}, r + 0.12f, r + 0.12f, 24, {0.22f, 0.24f, 0.22f});
    k[StreetSlot::Metal].cylinder({0.f, h + 0.05f, 0.f}, {0.f, h + 0.45f, 0.f}, r + 0.05f, 0.08f, 24, {0.22f, 0.24f, 0.22f});
    k[StreetSlot::Metal].cylinder({0.f, h + 0.45f, 0.f}, {0.f, h + 0.6f, 0.f}, 0.06f, 0.f, 8, {0.6f, 0.5f, 0.2f});
    return k.finish();
}

StreetAsset generateRecyclingContainers(unsigned seed) {
    Kit k;
    const Vec3 cols[3] = {{0.85f, 0.85f, 0.83f}, {0.42f, 0.26f, 0.14f}, {0.12f, 0.36f, 0.16f}};
    for (int i = 0; i < 3; ++i) {
        const float x = (i - 1) * 1.65f;
        const Vec3 c = cols[i] * (0.85f + 0.15f * rnd(seed, i));
        k[StreetSlot::Paint].box({x, 0.8f, 0.f}, {0.75f, 0.7f, 0.75f}, c);
        k[StreetSlot::Paint].cylinder({x - 0.75f, 1.5f, 0.f}, {x + 0.75f, 1.5f, 0.f}, 0.32f, 0.32f, 14, c);
        k[StreetSlot::Rubber].disc({x, 1.42f, 0.76f}, {0.f, 0.f, 1.f}, {0.f, 1.f, 0.f}, 0.1f, 12, {0.03f, 0.03f, 0.03f});
        k[StreetSlot::Metal].cylinder({x, 1.82f, 0.f}, {x, 2.05f, 0.f}, 0.04f, 0.04f, 6, {0.6f, 0.6f, 0.6f}); // crane hook
        k[StreetSlot::Rubber].box({x, 0.06f, 0.f}, {0.7f, 0.06f, 0.7f}, {0.05f, 0.05f, 0.05f});
        // graffiti tags in seeded colors on the front
        if (rnd(seed, 10 + i) < 0.6f)
            k[StreetSlot::Paint].box({x + 0.2f * (rnd(seed, 20 + i) - 0.5f), 0.7f, 0.756f}, {0.35f, 0.15f, 0.004f},
                                     mixc(Vec3{0.9f, 0.1f, 0.6f}, Vec3{0.1f, 0.6f, 0.9f}, rnd(seed, 30 + i)));
    }
    return k.finish();
}

StreetAsset generateBench(unsigned seed) {
    Kit k;
    const Vec3 wood = mixc(Vec3{0.45f, 0.3f, 0.17f}, Vec3{0.55f, 0.38f, 0.22f}, rnd(seed, 1));
    for (int s = 0; s < 3; ++s) k[StreetSlot::Wood].box({0.f, 0.45f, -0.12f + s * 0.13f}, {0.9f, 0.02f, 0.05f}, wood);
    for (int s = 0; s < 2; ++s) k[StreetSlot::Wood].box({0.f, 0.62f + s * 0.14f, -0.24f - s * 0.03f}, {0.9f, 0.05f, 0.02f}, wood);
    for (float x : {-0.75f, 0.75f}) {
        k[StreetSlot::Metal].post(x, 0.f, 0.f, 0.44f, 0.025f, 0.2f, {0.15f, 0.15f, 0.16f});
        k[StreetSlot::Metal].post(x, -0.25f, 0.44f, 0.85f, 0.025f, 0.025f, {0.15f, 0.15f, 0.16f});
    }
    return k.finish();
}

StreetAsset generateBollard() {
    Kit k;
    k[StreetSlot::Metal].cylinder({0.f, 0.f, 0.f}, {0.f, 0.9f, 0.f}, 0.06f, 0.06f, 12, {0.4f, 0.42f, 0.44f});
    k[StreetSlot::Metal].cylinder({0.f, 0.9f, 0.f}, {0.f, 0.95f, 0.f}, 0.065f, 0.02f, 12, {0.4f, 0.42f, 0.44f});
    k[StreetSlot::Paint].cylinder({0.f, 0.72f, 0.f}, {0.f, 0.8f, 0.f}, 0.062f, 0.062f, 12, {0.85f, 0.85f, 0.85f}, false);
    k[StreetSlot::Paint].cylinder({0.f, 0.6f, 0.f}, {0.f, 0.66f, 0.f}, 0.062f, 0.062f, 12, {0.8f, 0.1f, 0.05f}, false);
    return k.finish();
}

StreetAsset generateHydrant() {
    Kit k;
    MeshBuilder& P = k[StreetSlot::Paint];
    const Vec3 red{0.75f, 0.08f, 0.05f};
    P.cylinder({0.f, 0.f, 0.f}, {0.f, 0.1f, 0.f}, 0.16f, 0.15f, 12, red);
    P.cylinder({0.f, 0.1f, 0.f}, {0.f, 0.75f, 0.f}, 0.1f, 0.1f, 12, red);
    P.cylinder({0.f, 0.75f, 0.f}, {0.f, 0.9f, 0.f}, 0.12f, 0.04f, 12, red);
    for (float sx : {-1.f, 1.f}) P.cylinder({0.f, 0.55f, 0.f}, {sx * 0.18f, 0.55f, 0.f}, 0.05f, 0.05f, 8, red);
    k[StreetSlot::Chrome].cylinder({0.f, 0.5f, 0.f}, {0.f, 0.5f, 0.16f}, 0.06f, 0.06f, 8, {0.6f, 0.55f, 0.35f});
    return k.finish();
}

StreetAsset generateBikeStand(int bays) {
    Kit k;
    bays = std::max(1, std::min(bays, 12));
    for (int i = 0; i < bays; ++i) {
        const float x = (i - (bays - 1) * 0.5f) * 0.75f;
        MeshBuilder& M = k[StreetSlot::Metal];
        const Vec3 c{0.5f, 0.52f, 0.54f};
        M.cylinder({x, 0.f, -0.35f}, {x, 0.75f, -0.35f}, 0.025f, 0.025f, 8, c);
        M.cylinder({x, 0.f, 0.35f}, {x, 0.75f, 0.35f}, 0.025f, 0.025f, 8, c);
        M.cylinder({x, 0.75f, -0.35f}, {x, 0.8f, 0.f}, 0.025f, 0.025f, 8, c);
        M.cylinder({x, 0.8f, 0.f}, {x, 0.75f, 0.35f}, 0.025f, 0.025f, 8, c);
    }
    return k.finish();
}

StreetAsset generateConstructionBarrier(float width) {
    Kit k;
    const float w = std::max(0.6f, width) * 0.5f;
    for (float x : {-w + 0.05f, w - 0.05f}) {
        k[StreetSlot::Paint].post(x, 0.f, 0.f, 1.05f, 0.03f, 0.03f, {0.9f, 0.9f, 0.9f});
        k[StreetSlot::Rubber].box({x, 0.05f, 0.f}, {0.08f, 0.05f, 0.35f}, {0.06f, 0.06f, 0.06f}); // rubber foot
    }
    const int n = std::max(4, static_cast<int>(width / 0.25f));
    for (int s = 0; s < n; ++s) {
        const float x0 = -w + 2.f * w * s / n, x1 = -w + 2.f * w * (s + 1) / n;
        k[StreetSlot::Paint].box({(x0 + x1) * 0.5f, 0.9f, 0.f}, {(x1 - x0) * 0.5f, 0.12f, 0.02f},
                                 s % 2 ? Vec3{0.92f, 0.92f, 0.9f} : Vec3{0.78f, 0.05f, 0.04f});
    }
    k[StreetSlot::Signal].box({-w + 0.05f, 1.12f, 0.f}, {0.07f, 0.07f, 0.04f}, {1.f, 0.6f, 0.1f}); // warning lamp
    k.light(LK::Hazard, {-w + 0.05f, 1.2f, 0.1f}, {0.f, 0.f, 1.f}, {1.f, 0.55f, 0.1f});
    return k.finish();
}

StreetAsset generateBarricade(float width, unsigned seed) {
    Kit k;
    const int n = std::max(2, static_cast<int>(width / 1.5f));
    for (int i = 0; i < n; ++i) {
        const float x = -width * 0.5f + (i + 0.5f) * width / n + 0.3f * (rnd(seed, i) - 0.5f);
        const float yaw = 0.35f * (rnd(seed, 10 + i) - 0.5f);
        k.setTransform(fm::translate({x, 0.f, 0.3f * (rnd(seed, 20 + i) - 0.5f)}) * fm::rotateY(yaw));
        const int layers = 2 + static_cast<int>(rnd(seed, 30 + i) * 3.f);
        for (int s = 0; s < layers; ++s) { // pallets: deck boards + blocks
            const float y = s * 0.15f;
            for (int b = 0; b < 5; ++b) k[StreetSlot::Wood].box({0.f, y + 0.13f, -0.48f + b * 0.24f}, {0.6f, 0.012f, 0.05f}, {0.52f, 0.42f, 0.29f});
            for (float bx : {-0.5f, 0.f, 0.5f}) k[StreetSlot::Wood].box({bx, y + 0.06f, 0.f}, {0.05f, 0.05f, 0.5f}, {0.47f, 0.37f, 0.25f});
        }
        if (rnd(seed, 40 + i) < 0.6f) // planks leaning on the pile
            k[StreetSlot::Wood].transform = k[StreetSlot::Wood].transform * fm::translate({0.f, 0.f, -0.5f}) * fm::rotateX(-0.5f);
        k[StreetSlot::Wood].box({0.f, 0.55f, 0.f}, {0.7f, 0.5f, 0.015f}, {0.45f, 0.36f, 0.24f});
        if (i % 2 == 0) { // oil drum
            const Vec3 dc = rnd(seed, 50 + i) < 0.5f ? Vec3{0.45f, 0.18f, 0.08f} : Vec3{0.15f, 0.3f, 0.5f};
            k[StreetSlot::Paint].cylinder({0.75f, 0.f, 0.7f}, {0.75f, 0.88f, 0.7f}, 0.29f, 0.29f, 16, dc);
            for (float ry : {0.3f, 0.58f})
                k[StreetSlot::Paint].cylinder({0.75f, ry, 0.7f}, {0.75f, ry + 0.03f, 0.7f}, 0.3f, 0.3f, 16, dc * 0.8f, false);
        }
        if (i % 3 == 1) // stacked tyres
            for (int t = 0; t < 3; ++t)
                k[StreetSlot::Rubber].cylinder({-0.8f, t * 0.2f, 0.6f}, {-0.8f, t * 0.2f + 0.2f, 0.6f}, 0.33f, 0.33f, 14, {0.03f, 0.03f, 0.03f});
    }
    return k.finish();
}

StreetAsset generateMailbox(const Vec3& color) {
    Kit k;
    k[StreetSlot::Metal].post(0.f, 0.f, 0.f, 1.0f, 0.03f, 0.03f, {0.2f, 0.2f, 0.2f});
    k[StreetSlot::Paint].box({0.f, 1.12f, 0.f}, {0.18f, 0.14f, 0.12f}, color);
    k[StreetSlot::Paint].box({0.f, 1.2f, 0.122f}, {0.12f, 0.012f, 0.004f}, color * 0.6f); // slot
    k[StreetSlot::Chrome].box({0.f, 1.06f, 0.122f}, {0.06f, 0.02f, 0.004f}, {0.85f, 0.85f, 0.85f}); // name plate
    return k.finish();
}

// =========================================================================================
// Allotment garden
// =========================================================================================
StreetAsset generateGardenShed(const GardenShedParams& p) {
    Kit k;
    const Vec3 wc = p.wallColor * (0.9f + 0.2f * rnd(p.seed, 1));
    MeshBuilder& W = k[StreetSlot::Wood];
    // walls: board cladding (vertical battens over a body box)
    W.box({0.f, 1.1f, 0.f}, {1.6f, 1.1f, 1.3f}, wc);
    for (int i = 0; i < 16; ++i) {
        const float x = -1.55f + i * 0.207f;
        W.box({x, 1.1f, 1.305f}, {0.015f, 1.08f, 0.01f}, wc * 0.85f);
        W.box({x, 1.1f, -1.305f}, {0.015f, 1.08f, 0.01f}, wc * 0.85f);
    }
    W.box({0.f, 0.08f, 0.f}, {1.66f, 0.08f, 1.36f}, {0.3f, 0.28f, 0.26f}); // concrete base
    // roof (roofing felt), sagging and darker when ruined
    const Vec3 rc = p.ruined ? Vec3{0.08f, 0.075f, 0.07f} : Vec3{0.13f, 0.13f, 0.14f};
    k[StreetSlot::Roofing].gable({0.f, 0.f, 0.f}, 1.85f, 1.65f, 2.2f, p.ruined ? 2.7f : 2.85f, rc);
    W.gable({0.f, 0.f, 0.f}, 1.6f, 1.3f, 2.2f, p.ruined ? 2.62f : 2.78f, wc); // gable walls
    W.box({0.f, 2.18f, 1.42f}, {1.86f, 0.06f, 0.02f}, {0.85f, 0.85f, 0.8f}); // fascia board
    // door (sagging when ruined) and window
    {
        MeshBuilder& D = k[StreetSlot::Wood];
        const Mat4 keep = D.transform;
        if (p.ruined) D.transform = keep * hingeY({-1.12f, 0.f, 1.31f}, 0.9f);
        D.box({-0.7f, 0.95f, 1.31f}, {0.42f, 0.93f, 0.025f}, {0.3f, 0.2f, 0.12f});
        D.transform = keep;
        k[StreetSlot::Chrome].box({-0.36f, 1.0f, 1.345f}, {0.015f, 0.05f, 0.012f}, {0.6f, 0.55f, 0.4f});
    }
    if (!p.ruined) {
        MeshBuilder& Gw = p.litWindow ? k[StreetSlot::WindowGlow] : k[StreetSlot::Glass];
        Gw.box({0.62f, 1.38f, 1.31f}, {0.45f, 0.35f, 0.015f}, {0.8f, 0.8f, 0.8f});
        if (p.litWindow) k.light(LK::Window, {0.62f, 1.4f, 1.6f}, {0.f, 0.f, 1.f}, {1.f, 0.6f, 0.3f});
    } else {
        k[StreetSlot::Rubber].box({0.62f, 1.38f, 1.30f}, {0.45f, 0.35f, 0.012f}, {0.02f, 0.02f, 0.02f}); // dark hole
        for (int i = 0; i < 3; ++i) // shards left in the frame
            k[StreetSlot::Glass].box({0.3f + i * 0.3f, 1.08f + 0.05f * i, 1.315f}, {0.08f, 0.06f, 0.006f}, {0.8f, 0.8f, 0.8f});
    }
    W.box({0.62f, 1.38f, 1.33f}, {0.5f, 0.03f, 0.012f}, {0.85f, 0.85f, 0.8f});
    W.box({0.62f, 1.38f, 1.33f}, {0.02f, 0.38f, 0.012f}, {0.85f, 0.85f, 0.8f});
    W.box({0.62f, 1.0f, 1.36f}, {0.55f, 0.025f, 0.06f}, {0.85f, 0.85f, 0.8f}); // sill
    k[StreetSlot::Foliage].box({0.62f, 1.1f, 1.42f}, {0.4f, 0.08f, 0.07f}, {0.6f, 0.15f, 0.2f}); // flower box
    if (p.veranda) {
        W.box({0.f, 0.06f, 1.9f}, {1.6f, 0.06f, 0.6f}, {0.4f, 0.32f, 0.22f});
        for (float x : {-1.5f, 1.5f}) W.post(x, 2.4f, 0.f, 2.15f, 0.05f, 0.05f, {0.4f, 0.3f, 0.2f});
        k[StreetSlot::Roofing].box({0.f, 2.18f, 2.0f}, {1.75f, 0.03f, 0.55f}, rc);
        // two folding chairs
        for (float x : {-0.9f, 0.9f}) {
            k[StreetSlot::Metal].post(x, 2.0f, 0.12f, 0.55f, 0.02f, 0.2f, {0.3f, 0.3f, 0.3f});
            k[StreetSlot::Paint].box({x, 0.55f, 2.0f}, {0.22f, 0.02f, 0.2f}, mixc(Vec3{0.2f, 0.4f, 0.7f}, Vec3{0.8f, 0.3f, 0.1f}, rnd(p.seed, 3)));
            k[StreetSlot::Paint].box({x, 0.85f, 1.82f}, {0.22f, 0.25f, 0.02f}, mixc(Vec3{0.2f, 0.4f, 0.7f}, Vec3{0.8f, 0.3f, 0.1f}, rnd(p.seed, 3)));
        }
    }
    // stovepipe and a rain gutter + downpipe into a barrel spot
    k[StreetSlot::Metal].cylinder({1.1f, 2.4f, -0.6f}, {1.1f, 3.25f, -0.6f}, 0.06f, 0.06f, 8, {0.25f, 0.25f, 0.25f});
    k[StreetSlot::Metal].box({0.f, 2.17f, -1.7f}, {1.85f, 0.04f, 0.05f}, {0.5f, 0.5f, 0.52f});
    k[StreetSlot::Metal].cylinder({1.8f, 2.15f, -1.7f}, {1.8f, 0.95f, -1.7f}, 0.04f, 0.04f, 8, {0.5f, 0.5f, 0.52f});
    return k.finish();
}

StreetAsset generateGreenhouse(unsigned seed) {
    Kit k;
    (void)seed;
    const float hx = 1.2f, hz = 1.6f, h = 1.9f;
    MeshBuilder& M = k[StreetSlot::Metal];
    const Vec3 fc{0.75f, 0.76f, 0.77f};
    for (float x : {-hx, hx})
        for (float z = -hz; z <= hz + 0.01f; z += hz / 2.f) M.post(x, z, 0.f, h, 0.025f, 0.025f, fc);
    M.box({0.f, h, -hz}, {hx, 0.025f, 0.025f}, fc);
    M.box({0.f, h, hz}, {hx, 0.025f, 0.025f}, fc);
    M.box({0.f, h + 0.55f, 0.f}, {0.03f, 0.03f, hz}, fc);
    // glass: walls + gable roof
    k[StreetSlot::Glass].box({0.f, h * 0.5f, 0.f}, {hx - 0.01f, h * 0.5f, hz - 0.01f}, {0.85f, 0.9f, 0.88f});
    k[StreetSlot::Glass].gable({0.f, 0.f, 0.f}, hz, hx, h, h + 0.55f, {0.85f, 0.9f, 0.88f});
    // tomato plants inside
    for (int i = 0; i < 4; ++i) {
        const float z = -1.2f + i * 0.8f;
        k[StreetSlot::Foliage].box({-0.6f, 0.6f, z}, {0.2f, 0.6f, 0.2f}, {0.2f, 0.4f, 0.12f});
        k[StreetSlot::Foliage].box({-0.6f, 0.9f, z + 0.15f}, {0.05f, 0.05f, 0.05f}, {0.8f, 0.1f, 0.05f});
    }
    return k.finish();
}

StreetAsset generateRaisedBed(unsigned seed) {
    Kit k;
    k[StreetSlot::Wood].box({0.f, 0.22f, 0.f}, {1.0f, 0.22f, 0.6f}, {0.38f, 0.26f, 0.15f});
    k[StreetSlot::Paint].box({0.f, 0.45f, 0.f}, {0.92f, 0.02f, 0.52f}, {0.13f, 0.09f, 0.06f}); // soil
    const int kind = static_cast<int>(rnd(seed, 1) * 3.f);
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 2; ++r) {
            const Vec3 pos{-0.6f + 0.4f * c, 0.55f, -0.2f + 0.4f * r};
            if (kind == 0) k[StreetSlot::Foliage].box(pos, {0.13f, 0.1f, 0.13f}, {0.25f, 0.4f, 0.1f}); // cabbage
            else if (kind == 1) k[StreetSlot::Foliage].cylinder(pos - Vec3{0.f, 0.08f, 0.f}, pos + Vec3{0.f, 0.15f, 0.f}, 0.04f, 0.f, 6, {0.2f, 0.45f, 0.12f}); // leek
            else k[StreetSlot::Foliage].box(pos, {0.16f, 0.06f, 0.16f}, {0.7f, 0.4f, 0.05f}); // pumpkin
        }
    return k.finish();
}

StreetAsset generateRainBarrel(unsigned seed) {
    Kit k;
    const Vec3 c = rnd(seed, 1) < 0.5f ? Vec3{0.15f, 0.3f, 0.16f} : Vec3{0.2f, 0.22f, 0.4f};
    k[StreetSlot::Paint].cylinder({0.f, 0.f, 0.f}, {0.f, 0.95f, 0.f}, 0.33f, 0.37f, 16, c);
    k[StreetSlot::Paint].cylinder({0.f, 0.95f, 0.f}, {0.f, 0.98f, 0.f}, 0.38f, 0.38f, 16, c * 0.8f);
    k[StreetSlot::Chrome].cylinder({0.3f, 0.15f, 0.f}, {0.42f, 0.15f, 0.f}, 0.025f, 0.02f, 6, {0.6f, 0.55f, 0.3f}); // tap
    return k.finish();
}

StreetAsset generateGardenGnome(unsigned seed) {
    Kit k;
    MeshBuilder& P = k[StreetSlot::Paint];
    const Vec3 coat = rnd(seed, 1) < 0.5f ? Vec3{0.2f, 0.35f, 0.6f} : Vec3{0.25f, 0.5f, 0.2f};
    P.cylinder({0.f, 0.f, 0.f}, {0.f, 0.05f, 0.f}, 0.07f, 0.07f, 8, {0.3f, 0.2f, 0.1f});
    P.cylinder({0.f, 0.05f, 0.f}, {0.f, 0.2f, 0.f}, 0.08f, 0.065f, 10, coat);
    P.cylinder({0.f, 0.2f, 0.f}, {0.f, 0.27f, 0.f}, 0.055f, 0.05f, 10, {0.92f, 0.72f, 0.58f});
    P.cylinder({0.f, 0.17f, 0.04f}, {0.f, 0.22f, 0.06f}, 0.05f, 0.01f, 8, {0.9f, 0.9f, 0.88f}); // beard
    P.cylinder({0.f, 0.26f, 0.f}, {0.f, 0.43f, -0.02f}, 0.065f, 0.f, 10, {0.78f, 0.06f, 0.04f});
    if (rnd(seed, 2) < 0.5f) k[StreetSlot::Wood].cylinder({0.07f, 0.03f, 0.03f}, {0.07f, 0.28f, 0.03f}, 0.008f, 0.008f, 4, {0.4f, 0.3f, 0.2f}); // shovel
    return k.finish();
}

StreetAsset generateCompostBin(unsigned seed) {
    Kit k;
    for (int s = 0; s < 6; ++s) {
        const float y = 0.08f + s * 0.15f;
        for (float z : {-0.6f, 0.6f}) k[StreetSlot::Wood].box({0.f, y, z}, {0.6f, 0.05f, 0.02f}, {0.32f, 0.23f, 0.14f});
        for (float x : {-0.6f, 0.6f}) k[StreetSlot::Wood].box({x, y, 0.f}, {0.02f, 0.05f, 0.6f}, {0.32f, 0.23f, 0.14f});
    }
    k[StreetSlot::Foliage].box({0.f, 0.6f + 0.1f * rnd(seed, 1), 0.f}, {0.56f, 0.12f, 0.56f}, {0.22f, 0.17f, 0.08f});
    return k.finish();
}

StreetAsset generatePicketFence(float length, float height, float gateAt, unsigned seed) {
    Kit k;
    MeshBuilder& W = k[StreetSlot::Wood];
    const Vec3 c = mixc(Vec3{0.58f, 0.52f, 0.42f}, Vec3{0.85f, 0.85f, 0.82f}, rnd(seed, 1) < 0.3f ? 1.f : 0.f);
    for (float x = 0.06f; x < length; x += 0.15f) {
        if (gateAt >= 0.f && std::fabs(x - gateAt) < 0.55f) continue;
        const float h = height * (0.96f + 0.08f * rnd(seed, static_cast<unsigned>(x * 100.f)));
        W.post(x, 0.f, 0.03f, h, 0.045f, 0.012f, c);
        W.cylinder({x, h, 0.f}, {x, h + 0.06f, 0.f}, 0.03f, 0.f, 4, c); // pointed top
    }
    for (float y : {0.25f, height - 0.2f}) W.box({length * 0.5f, y, -0.03f}, {length * 0.5f, 0.03f, 0.015f}, c * 0.9f);
    for (float x = 0.f; x <= length + 0.01f; x += 2.f) W.post(x, -0.06f, 0.f, height + 0.05f, 0.04f, 0.04f, c * 0.8f);
    return k.finish();
}

// =========================================================================================
// Sign textures
// =========================================================================================
namespace {
struct Img {
    SignImage s;
    void init(int w, int h, const Vec3& c) {
        s.width = w;
        s.height = h;
        s.rgba.assign(static_cast<std::size_t>(w) * h * 4, 255);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) set(x, y, c);
    }
    // (x, y) with y = 0 at the TOP (text layout), stored with row 0 = bottom
    void set(int x, int y, const Vec3& c) {
        if (x < 0 || y < 0 || x >= s.width || y >= s.height) return;
        unsigned char* p = &s.rgba[(static_cast<std::size_t>(s.height - 1 - y) * s.width + x) * 4];
        p[0] = static_cast<unsigned char>(std::clamp(c.x, 0.f, 1.f) * 255.f + 0.5f);
        p[1] = static_cast<unsigned char>(std::clamp(c.y, 0.f, 1.f) * 255.f + 0.5f);
        p[2] = static_cast<unsigned char>(std::clamp(c.z, 0.f, 1.f) * 255.f + 0.5f);
        p[3] = 255;
    }
    // text with the embedded 8x8 font, centered on (cx, cy)
    void text(const std::string& t, int scale, int cx, int cy, const Vec3& c) {
        const int g = fuhgl::render::kFontGlyphSize;
        const int w = static_cast<int>(t.size()) * g * scale, h = g * scale;
        const int x0 = cx - w / 2, y0 = cy - h / 2;
        for (std::size_t i = 0; i < t.size(); ++i) {
            const std::uint8_t* rows = fuhgl::render::font8x8Glyph(static_cast<unsigned char>(t[i]));
            for (int gy = 0; gy < g; ++gy)
                for (int gx = 0; gx < g; ++gx)
                    if (rows[gy] & (1u << gx))
                        for (int sy = 0; sy < scale; ++sy)
                            for (int sx = 0; sx < scale; ++sx)
                                set(x0 + (static_cast<int>(i) * g + gx) * scale + sx, y0 + gy * scale + sy, c);
        }
    }
};
} // namespace

SignImage makeTextSign(const std::string& text, const SignStyle& st) {
    Img im;
    const int g = fuhgl::render::kFontGlyphSize;
    const int scale = std::max(1, st.scale);
    const int w = static_cast<int>(std::max<std::size_t>(1, text.size())) * g * scale + 2 * (st.padding + st.border);
    const int h = g * scale + 2 * (st.padding + st.border);
    im.init(w, h, st.background);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (x < st.border || y < st.border || x >= w - st.border || y >= h - st.border) im.set(x, y, st.foreground);
    im.text(text, scale, w / 2, h / 2, st.foreground);
    return im.s;
}

SignImage makeBusStopSign(int size) {
    Img im;
    size = std::max(32, size);
    const Vec3 yellow{0.95f, 0.78f, 0.05f}, green{0.05f, 0.45f, 0.2f};
    im.init(size, size, yellow);
    const float c = (size - 1) * 0.5f;
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x)
            if (std::hypot(x - c, y - c) > size * 0.42f) im.set(x, y, green);
    im.text("H", std::max(1, size / 14), size / 2, size / 2, green);
    return im.s;
}

SignImage makeRoundSign(const std::string& text, int size) {
    Img im;
    size = std::max(32, size);
    im.init(size, size, {0.95f, 0.95f, 0.95f});
    const float c = (size - 1) * 0.5f;
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            const float r = std::hypot(x - c, y - c);
            if (r > size * 0.36f) im.set(x, y, {0.8f, 0.05f, 0.05f});
            if (r > size * 0.48f) im.set(x, y, {0.9f, 0.9f, 0.9f});
        }
    const int scale = std::max(1, static_cast<int>(size * 0.55f / (8.f * std::max<std::size_t>(1, text.size()))));
    im.text(text, scale, size / 2, size / 2, {0.03f, 0.03f, 0.03f});
    return im.s;
}

SignImage makeTriangleSign(const std::string& text, int size) {
    Img im;
    size = std::max(32, size);
    im.init(size, size, {0.95f, 0.95f, 0.95f});
    // the triangle covers uv (0,0) (1,0) (0.5,1): rows from the bottom
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            const float v = 1.f - (y + 0.5f) / size, u = (x + 0.5f) / size; // v from bottom
            const float half = 0.5f * (1.f - v);
            const float d = std::min({v, half - std::fabs(u - 0.5f)});
            if (d < 0.1f) im.set(x, y, {0.8f, 0.05f, 0.05f});
        }
    im.text(text, std::max(1, size / 24), size / 2, static_cast<int>(size * 0.62f), {0.03f, 0.03f, 0.03f});
    return im.s;
}

} // namespace fuhglgraphics::procedural
