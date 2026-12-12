#pragma once

/// @file street_assets.hpp
/// @brief Procedural modern street and allotment-garden assets (German small-town look): cars
/// (several bodies, police livery, crashed / burnt-out states), street lamps, a bus shelter,
/// traffic and street-name signs, an advertising pillar (Litfaßsäule), recycling containers,
/// bench, bollard, hydrant, bike stand, construction barrier, pallet barricade with oil drums,
/// garden sheds (Lauben), greenhouses, raised beds, rain barrels, garden gnomes and picket
/// fences, plus CPU sign textures (bitmap-font text signs, bus-stop and round traffic signs).
///
/// Every generator returns a StreetAsset: one MeshData per material slot (the app gives each
/// slot its own MeshEntry: paint, glass, lamp glow, ...) and light hints (where the app puts
/// point / spot lights: lamp heads, headlights, beacons, lit windows). Local space: base at
/// y = 0, the asset faces +z (cars drive toward +z, signs show their face to +z). Units are
/// meters. Pure CPU, deterministic for equal parameters.

#include "mesh_builder.hpp"

#include <array>
#include <string>
#include <vector>

namespace fuhglgraphics::procedural {

/// @brief Material slot of a street asset (one MeshEntry each).
enum class StreetSlot {
    Paint = 0,   ///< painted metal / plastic body (vertex color = paint)
    Glass,       ///< windows (dark reflective)
    Rubber,      ///< tyres, black plastic, seals
    Chrome,      ///< rims, plates, polished metal
    HeadLight,   ///< headlight lenses (emissive when on)
    TailLight,   ///< rear / brake lights (red emissive)
    Signal,      ///< turn signals / hazard blinkers (amber emissive, animated by the app)
    Beacon,      ///< police / emergency beacons (blue emissive, animated by the app)
    Metal,       ///< galvanized / painted steel (poles, frames)
    Wood,        ///< timber
    Roofing,     ///< roofing felt / sheet roofs
    LampGlow,    ///< street-lamp diffusers (emissive at night)
    WindowGlow,  ///< lit windows (emissive at night)
    Foliage,     ///< plants inside an asset (vegetables, planters)
    Textured,    ///< faces with 0..1 UVs for a sign / poster texture (albedoTexture)
    Count
};
inline constexpr int kStreetSlotCount = static_cast<int>(StreetSlot::Count);

/// @brief Where an asset wants a light.
struct StreetLightHint {
    enum class Kind { Lamp, Headlight, Hazard, Beacon, Window, Fire };
    Kind kind = Kind::Lamp;
    fuhgl::math::Vec3 position{};               ///< local space
    fuhgl::math::Vec3 direction{0.f, -1.f, 0.f}; ///< spot / headlight aim
    fuhgl::math::Vec3 color{1.f, 0.8f, 0.55f};
};

struct StreetAsset {
    std::array<fuhgl::render::MeshData, kStreetSlotCount> slots;
    std::vector<StreetLightHint> lights;
    fuhgl::render::MeshData& slot(StreetSlot s) { return slots[static_cast<std::size_t>(s)]; }
    const fuhgl::render::MeshData& slot(StreetSlot s) const { return slots[static_cast<std::size_t>(s)]; }
    /// @brief Total vertex count over all slots.
    std::size_t vertexCount() const;
};

/// @brief Appends `src` transformed by `xf` into `dst` slot by slot (lights too). Batches many
/// placed assets into one asset (one draw call per slot).
void appendStreetAsset(StreetAsset& dst, const StreetAsset& src, const fuhgl::math::Mat4& xf);

// --- vehicles -------------------------------------------------------------------------------
enum class CarBody { Hatchback = 0, Sedan, Estate, Compact, Van };
struct CarParams {
    CarBody body = CarBody::Hatchback;
    fuhgl::math::Vec3 color{0.6f, 0.05f, 0.04f};
    unsigned seed = 1;
    float driverDoor = 0.f;    ///< opening angle of the driver (left) door, radians
    float passengerDoor = 0.f; ///< opening angle of the passenger (right) door, radians
    float crumple = 0.f;       ///< 0..0.8 m crushed front (crash)
    bool burnt = false;        ///< burnt out: charred shell, no glass, no tyres
    bool police = false;       ///< white with blue livery + light bar (Beacon hints)
    bool roofRack = false;
};
StreetAsset generateCar(const CarParams& p);

// --- street furniture ---------------------------------------------------------------------
struct StreetLampParams {
    float height = 6.2f;  ///< pole height
    float arm = 1.55f;    ///< reach of the arm over the road (toward -x)
    float tilt = 0.f;     ///< lean of the pole (radians, about z: a car hit it)
    bool broken = false;  ///< no diffuser glow, no light hint
};
StreetAsset generateStreetLamp(const StreetLampParams& p);

/// @brief Bus shelter (open toward +z ... -x side is the road), bench, bin, the stop pole with
/// a round sign face (Textured slot, use makeBusStopSign()) and a timetable.
StreetAsset generateBusShelter(unsigned seed = 1);

/// @brief Sign plate on a post. The plate shows its Textured face (0..1 UVs) toward +z and the
/// back toward -z. shape: 0 = rectangle (width x height), 1 = disc (diameter = width),
/// 2 = triangle (point up).
StreetAsset generateSignPost(float width, float height, int shape, float postHeight = 2.4f, bool twoSided = true);

/// @brief Advertising pillar (Litfaßsäule) with seeded posters and a crown.
StreetAsset generateAdvertisingPillar(unsigned seed = 1);
/// @brief Row of three recycling containers (white / brown / green glass).
StreetAsset generateRecyclingContainers(unsigned seed = 1);
StreetAsset generateBench(unsigned seed = 1);
StreetAsset generateBollard();
StreetAsset generateHydrant();
StreetAsset generateBikeStand(int bays = 4);
/// @brief Red / white construction barrier (Absperrschranke) on two feet, `width` m wide.
StreetAsset generateConstructionBarrier(float width = 2.f);
/// @brief Pallets, planks and oil drums piled into a road block `width` m wide.
StreetAsset generateBarricade(float width = 8.f, unsigned seed = 1);
/// @brief Mailbox on a post (color = box paint).
StreetAsset generateMailbox(const fuhgl::math::Vec3& color);

// --- allotment garden -----------------------------------------------------------------------
struct GardenShedParams {
    fuhgl::math::Vec3 wallColor{0.25f, 0.38f, 0.22f};
    unsigned seed = 1;
    bool litWindow = false;  ///< window glass in WindowGlow (+ a Window light hint)
    bool ruined = false;     ///< broken window, sagging door, darker roof
    bool veranda = true;     ///< small deck + roof overhang in front
};
/// @brief Garden shed (Laube), about 3.2 x 2.6 m, door + window on the +z front.
StreetAsset generateGardenShed(const GardenShedParams& p);
StreetAsset generateGreenhouse(unsigned seed = 1);
StreetAsset generateRaisedBed(unsigned seed = 1);
StreetAsset generateRainBarrel(unsigned seed = 1);
StreetAsset generateGardenGnome(unsigned seed = 1);
StreetAsset generateCompostBin(unsigned seed = 1);
/// @brief Picket fence along +x from 0 to `length` (gate gap optional at `gateAt` >= 0).
StreetAsset generatePicketFence(float length, float height = 0.95f, float gateAt = -1.f, unsigned seed = 1);

// --- sign textures ------------------------------------------------------------------------
/// @brief RGBA8 image, row 0 = bottom (v = 0), so standard 0..1 UVs show it upright.
struct SignImage {
    int width = 0, height = 0;
    std::vector<unsigned char> rgba;
};
struct SignStyle {
    fuhgl::math::Vec3 background{0.95f, 0.95f, 0.93f};
    fuhgl::math::Vec3 foreground{0.05f, 0.05f, 0.05f};
    int scale = 4;     ///< pixels per font pixel (embedded 8x8 font)
    int border = 3;    ///< frame width in pixels (foreground color), 0 = none
    int padding = 10;  ///< pixels between frame and text
};
/// @brief Text sign (street names, club boards) in the embedded 8x8 bitmap font (ASCII).
SignImage makeTextSign(const std::string& text, const SignStyle& style = {});
/// @brief German bus stop sign: yellow disc, green ring, green "H".
SignImage makeBusStopSign(int size = 128);
/// @brief Round regulatory sign: white disc, red ring, black text (e.g. "30").
SignImage makeRoundSign(const std::string& text, int size = 128);
/// @brief Warning triangle: white field, red border, black symbol text (e.g. "!").
SignImage makeTriangleSign(const std::string& text, int size = 128);

} // namespace fuhglgraphics::procedural
