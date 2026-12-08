#pragma once

#include "core/server_string_ids.h"
#include "game/eq_strings.h"
#include "game/spells.h"

namespace hailstone::game {

inline std::string spell_display_name(const EqStrings& strings, const SpellTable& spells, std::uint32_t id) {
    if (auto name = strings.db_string(id, core::kSpellNameOverlayType); !name.empty()) return name;
    if (const auto* spell = spells.get(id)) return spell->name;
    return {};
}

} // namespace hailstone::game
