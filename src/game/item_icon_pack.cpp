#include "game/item_icon_pack.h"

#include <cctype>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "assets/texture_overrides.h"
#include "core/log.h"

namespace hailstone::game {

namespace {

struct Registry {
    std::mutex mutex;
    std::filesystem::path folder; // the pack the cache below was made for
    std::uint64_t generation = ~0ull;
    std::map<std::string, std::uint32_t> by_idfile; // 0: the pack has none
    std::vector<std::filesystem::path> paths;       // synthetic number - kPackIconBase
};

Registry& registry() {
    static Registry r;
    return r;
}

} // namespace

std::uint32_t pack_icon_for(std::string_view id_file) {
    if (id_file.empty() || id_file.size() > 32) return 0;
    auto& texture_overrides = assets::texture_overrides();
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    if (const auto generation = texture_overrides.generation(); generation != r.generation) {
        // the pack changed: its pictures are looked for again (numbers already handed out stay valid)
        r.generation = generation;
        r.folder = texture_overrides.folder();
        r.by_idfile.clear();
    }
    if (r.folder.empty()) return 0;
    const auto& folder = r.folder;
    std::string key(id_file);
    for (char& c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (key.find_first_of("/\.:") != std::string::npos) return 0;
    if (auto it = r.by_idfile.find(key); it != r.by_idfile.end()) return it->second;
    std::uint32_t number = 0;
    std::error_code ec;
    for (const char* ext : {".png", ".PNG"}) {
        auto file = folder / "ui" / "item_icons" / (key + ext);
        if (std::filesystem::is_regular_file(file, ec)) {
            r.paths.push_back(std::move(file));
            number = kPackIconBase + static_cast<std::uint32_t>(r.paths.size() - 1);
            log::info("item icon: model {} uses {}", key, r.paths.back().string());
            break;
        }
    }
    r.by_idfile[key] = number;
    return number;
}

std::optional<std::filesystem::path> pack_icon_path(std::uint32_t icon) {
    if (icon < kPackIconBase) return std::nullopt;
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    const std::size_t n = icon - kPackIconBase;
    if (n >= r.paths.size()) return std::nullopt;
    return r.paths[n];
}

} // namespace hailstone::game
