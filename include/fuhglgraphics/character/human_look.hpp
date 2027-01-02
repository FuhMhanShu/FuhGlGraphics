#pragma once

/// @file human_look.hpp
/// @brief Skin of a base human as one picture: colour plus fine relief, painted from the masks that come with the
/// model (`skin_masks`: lips, brows, beard, scalp; `skin_surface`: openness to light, flush, lashes). Pure CPU.

#include <fuhglgraphics/character/human_base.hpp>

#include <cstdint>
#include <vector>

namespace fuhglgraphics::character {

struct HumanLook {
    float skinTone = 0.3f;    ///< 0 very light .. 1 very dark
    float undertone = 0.f;    ///< -1 rosy .. 1 golden
    float flush = 0.4f;       ///< 0 .. 1 redness of cheeks, nose, ears, knuckles
    float freckles = 0.f;     ///< 0 .. 1
    float wrinkles = 0.f;     ///< 0 .. 1 age spots and uneven tone
    float lips = 0.5f;        ///< 0 pale .. 1 strong colour
    float brows = 0.8f;       ///< 0 none .. 1 dense
    float beard = 0.f;        ///< 0 shaved .. 1 dense stubble (painted, no hair strands)
    float scalp = 1.f;        ///< 0 bald .. 1 covered; the ground below the hair
    fuhgl::math::Vec3 hairColor{0.10f, 0.06f, 0.035f}; ///< linear
    unsigned seed = 1u;       ///< pattern of freckles and spots
};

/// @brief Linear skin colour of a tone, without any markings.
fuhgl::math::Vec3 humanSkinColor(float skinTone, float undertone);

/// @brief RGBA8, `size` x `size`, first row = top. RGB are display values (square root of linear), as the forward
/// renderer reads colour textures; alpha is the relief, 0.5 = flat. Same input = same bytes. `size` 64..4096.
/// False when the model has no skin masks.
/// Cost: grows with the pixels; measured 0.12 s at 1024 and 0.46 s at 2048 on one cloud server core (x86-64, -O3).
/// Keep the result and share it.
bool paintHumanSkin(const HumanBase& base, const HumanLook& look, int size, std::vector<std::uint8_t>& rgba,
                    std::string* err = nullptr);

/// @brief The eye picture of the model with irises of the linear colour `iris`. RGBA8 display values, first row = top.
bool paintHumanEyes(const HumanBase& base, const fuhgl::math::Vec3& iris, std::vector<std::uint8_t>& rgba,
                    int& width, int& height, std::string* err = nullptr);

} // namespace fuhglgraphics::character
