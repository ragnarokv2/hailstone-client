#include "assets/item_model_hooks.h"

#include <exception>
#include <utility>

#include "assets/gltf_mesh.h"
#include "assets/texture_overrides.h"
#include "core/game_dir.h"
#include "core/hook_list.h"
#include "core/log.h"
#include "core/path_utf8.h"

namespace hailstone::assets {

namespace {

core::HookList<ItemModelSource, 8>& sources() {
    static core::HookList<ItemModelSource, 8> list;
    return list;
}

} // namespace

bool register_item_model_source(const ItemModelSource& source) { return source.find && sources().add(source); }

std::size_t item_model_source_count() { return sources().size(); }

void truncate_item_model_sources_for_tests(std::size_t count) { sources().truncate_for_tests(count); }

std::optional<ExtraItemModel> find_extra_item_model(std::uint32_t number) {
    // Extension past RoF2: explicit pack overrides use the same path as extension-supplied item meshes.
    if (auto path = texture_overrides().find_item_model(number)) {
        constexpr std::uint64_t kMaxItemGlbBytes = 64u << 20;
        std::string why = "cannot read item GLB";
        if (auto data = read_file(*path, kMaxItemGlbBytes)) {
            if (auto glb = read_glb(*data, &why); glb && !glb->mesh.indices.empty()) {
                if (glb->source_hash == 0) {
                    log::info("IT{}: using pack model {}", number, path_utf8(*path));
                    return ExtraItemModel{std::move(glb->mesh)};
                }
                why = "zone model source hash is not an item override";
            }
        }
        log::warn("IT{}: {}", number, why);
    }
    for (const ItemModelSource& s : sources().entries()) {
        try {
            if (auto model = s.find(number)) return model;
        } catch (const std::exception& e) {
            log::warn("IT{}: an extension's item model failed: {}", number, e.what());
        }
    }
    return std::nullopt;
}

bool has_extra_item_model(std::uint32_t number) {
    if (texture_overrides().find_item_model(number)) return true;
    for (const ItemModelSource& s : sources().entries()) {
        try {
            if (s.has ? s.has(number) : s.find(number).has_value()) return true;
        } catch (const std::exception& e) {
            log::warn("IT{}: an extension's item model failed: {}", number, e.what());
        }
    }
    return false;
}

std::optional<std::vector<std::byte>> read_extra_item_file(std::string_view name) {
    for (const ItemModelSource& s : sources().entries()) {
        if (!s.read_file) continue;
        try {
            if (auto bytes = s.read_file(name)) return bytes;
        } catch (const std::exception& e) {
            log::warn("{}: an extension's item file failed: {}", name, e.what());
        }
    }
    return std::nullopt;
}

std::vector<ItemGlow> extra_item_glows(std::uint32_t number) {
    for (const ItemModelSource& s : sources().entries()) {
        if (!s.glows) continue;
        try {
            if (auto glows = s.glows(number); !glows.empty()) return glows;
        } catch (const std::exception& e) {
            log::warn("IT{}: an extension's item glows failed: {}", number, e.what());
        }
    }
    return {};
}

HeldKind extra_held_kind(std::uint32_t number) {
    for (const ItemModelSource& s : sources().entries()) {
        if (!s.held_kind) continue;
        try {
            if (const HeldKind k = s.held_kind(number); k != HeldKind::Default) return k;
        } catch (const std::exception& e) {
            log::warn("IT{}: an extension's item kind failed: {}", number, e.what());
        }
    }
    return HeldKind::Default;
}

std::uint32_t try_extra_item_look(std::string_view keys, std::string* why) {
    std::string reason = "no extension tries item looks";
    for (const ItemModelSource& s : sources().entries()) {
        if (!s.try_look) continue;
        try {
            if (const std::uint32_t number = s.try_look(keys, &reason)) return number;
        } catch (const std::exception& e) {
            reason = e.what();
        }
    }
    if (why) *why = reason;
    return 0;
}

} // namespace hailstone::assets
