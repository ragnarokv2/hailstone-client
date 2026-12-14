#pragma once

// Extension past RoF2: short declarative effects on the spell pipeline, independent of any packaged M2 art.
#include <algorithm>
#include <array>
#include <cmath>
#include <locale>
#include <sstream>
#include <utility>

#include "game/effect_hooks.h"

namespace hailstone::game {

struct AuthoredParticle {
    std::string texture;
    float delay = 0, lifetime = 0;
    glm::vec3 offset{0}, velocity{0};
    float width = 0, end_width = 0, length = 0;
    glm::vec4 color{1};
    bool additive = false, streak = false, glow = false;
};

inline std::vector<AuthoredParticle> parse_authored_effect(std::string_view text) {
    std::vector<AuthoredParticle> out;
    std::istringstream lines{std::string(text)};
    for (std::string line; std::getline(lines, line);) {
        if (const auto comment = line.find('#'); comment != std::string::npos) line.resize(comment);
        std::istringstream row(line);
        row.imbue(std::locale::classic());
        std::string kind, texture;
        if (!(row >> kind)) continue;
        if (!(row >> texture) || out.size() == 64 || texture.size() > 80 ||
            texture.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_.-") != std::string::npos ||
            !texture.ends_with(".png"))
            return {};
        std::array<float, 15> v{};
        for (float& f : v)
            if (!(row >> f) || !std::isfinite(f) || std::abs(f) > 128) return {};
        std::string trailing;
        if ((row >> trailing) || v[0] < 0 || v[0] > 5 || v[1] <= 0 || v[1] > 5 ||
            v[8] <= 0 || v[9] <= 0 || v[10] < 0 ||
            std::any_of(v.begin() + 11, v.end(), [](float f) { return f < 0 || f > 1; }))
            return {};
        if (kind != "alpha" && kind != "add" && kind != "glow" && kind != "streak") return {};
        if ((kind == "streak") != (v[10] > 0)) return {};
        out.push_back({std::move(texture), v[0], v[1], {v[2],v[3],v[4]}, {v[5],v[6],v[7]},
                       v[8], v[9], v[10], {v[11],v[12],v[13],v[14]},
                       kind != "alpha", kind == "streak", kind == "glow"});
    }
    return out;
}

class AuthoredEffect final : public EffectRun {
public:
    AuthoredEffect(std::shared_ptr<const std::vector<AuthoredParticle>> particles, float scale, bool loop)
        : particles_(std::move(particles)), scale_(scale), loop_(loop) {
        for (const auto& p : *particles_) duration_ = std::max(duration_, p.delay + p.lifetime);
    }

    bool update(float dt, const glm::mat4& world) override {
        age_ += std::max(0.0f, dt);
        world_ = world;
        if (loop_ && duration_ > 0.0f && age_ >= duration_) age_ = std::fmod(age_, duration_);
        return !finished_ && age_ < duration_;
    }

    void finish() override { finished_ = true; }

    void layers(std::vector<EffectLayer>& out) const override {
        if (finished_) return;
        const auto first = out.size();
        for (const auto& p : *particles_) {
            const float elapsed = age_ - p.delay;
            if (elapsed < 0 || elapsed >= p.lifetime) continue;
            const float fraction = elapsed / p.lifetime;
            EffectQuad quad;
            quad.position = glm::vec3(world_ * glm::vec4((p.offset + p.velocity * elapsed) * scale_, 1.0f));
            quad.size = glm::vec2(glm::mix(p.width, p.end_width, fraction) * scale_);
            quad.along = glm::vec3(world_[0]) * (p.length * scale_);
            quad.color = p.color;
            quad.color.a *= 1.0f - fraction;
            auto layer = std::find_if(out.begin() + static_cast<std::ptrdiff_t>(first), out.end(),
                                      [&](const EffectLayer& l) {
                return l.texture == p.texture && l.additive == p.additive && l.streak == p.streak && l.glow == p.glow;
            });
            if (layer == out.end()) {
                auto& l = out.emplace_back();
                l.texture = p.texture;
                l.additive = p.additive;
                l.streak = p.streak;
                l.glow = p.glow;
                l.quads.push_back(quad);
            } else {
                layer->quads.push_back(quad);
            }
        }
    }

private:
    std::shared_ptr<const std::vector<AuthoredParticle>> particles_;
    glm::mat4 world_{1.0f};
    float scale_ = 1, age_ = 0, duration_ = 0;
    bool loop_ = false, finished_ = false;
};

} // namespace hailstone::game
