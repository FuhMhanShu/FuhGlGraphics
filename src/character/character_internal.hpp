#pragma once

// Internal helpers shared by the character runtime files (morph pass packing reused by the
// vertex-shader correctives).

#include <fuhglgraphics/character/character_asset.hpp>

#include <cstdint>
#include <vector>

namespace fuhglgraphics::character::detail {

/// @brief Transposes the target-major deltas of `lod` into a vertex-major CSR with half
/// deltas: entry = (half2(dp.xy), half2(dp.z, dn.x), half2(dn.yz), slot). `slotOfTarget[t]`
/// is the slot written for target t, or -1 to skip the target. Zero (half) deltas are dropped.
void packVertexMajor(const CharacterLod& lod, const std::vector<int>& slotOfTarget,
                     std::vector<std::uint32_t>& vertexRange, std::vector<std::uint32_t>& entries);

} // namespace fuhglgraphics::character::detail
