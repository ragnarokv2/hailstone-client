#pragma once

#include <cstdint>

namespace hailstone::core {

// Private db-string namespace for display labels loaded from a server's spell_names.txt.
inline constexpr std::uint32_t kSpellNameOverlayType = 0xffffffffu;

} // namespace hailstone::core
