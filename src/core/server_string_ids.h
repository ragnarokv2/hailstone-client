#pragma once

#include <cstdint>

namespace hailstone::core {

// Private db-string namespace for display labels loaded from a server's spell_names.txt.
inline constexpr std::uint32_t kSpellNameOverlayType = 0xffffffffu;
// The same for a server's skill_names.txt (skill id, name).
inline constexpr std::uint32_t kSkillNameOverlayType = 0xfffffffeu;

} // namespace hailstone::core
