#pragma once

/// @file era.hpp
/// @brief Historical era of the world generator scenarios (shared by houses, roads, bridges
/// and the world generator).

namespace fuhglgraphics::procedural {

/// @brief Historical era of a building / road / world. Modern = the default rules;
/// Medieval = timber frame, stone, thatch/shingles/slate, <= 3-4 storeys, cobbled / earth
/// roads, wood or stone bridges, no modern installations (glass shop fronts, garages, solar
/// panels, gutters, AC units, satellite dishes, lane markings); Antique = whitewashed plaster
/// or stone, clay-tile roofs, <= 2-3 storeys, Roman paved roads (large stone slabs), stone
/// arch bridges only. Each module applies the era as a rule layer on top of its climate /
/// resource / wealth rules.
enum class Era { Modern = 0, Medieval = 1, Antique = 2 };

/// @brief "modern" / "medieval" / "antique".
const char* eraName(Era e);
/// @brief Inverse of eraName(); false when unknown.
bool eraFromName(const char* name, Era& out);

} // namespace fuhglgraphics::procedural
