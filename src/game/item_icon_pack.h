#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>

namespace hailstone::game {

// Extension past RoF2: a texture pack can draw an item's icon itself. A picture `<pack>/ui/item_icons/<idfile>.png`
// (idfile, lower case, as the item's IDFile model names it: it90001.png) replaces the game's icon for every item with
// that model, wherever its icon is drawn. An item the pack has no picture for keeps its icon, so stock packs are unchanged.
// The item's icon number then becomes a synthetic one (kPackIconBase + n); UiTextures::item_icon draws it from its file.
inline constexpr std::uint32_t kPackIconBase = 0x70000000u;
// The synthetic icon number for `id_file`, or 0 when the pack has no picture for it.
std::uint32_t pack_icon_for(std::string_view id_file);
// The picture a synthetic icon number names.
std::optional<std::filesystem::path> pack_icon_path(std::uint32_t icon);

} // namespace hailstone::game
