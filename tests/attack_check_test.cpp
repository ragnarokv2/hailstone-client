#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "assets/zone.h"
#include "game/attack_check.h"
#include "game/collision.h"
#include "game/mechanics/abilities.h"
#include "game/spells.h"
#include "game/world_state.h"

namespace {

// A spells_us.txt line with the given columns set (the others 0, names empty, effects 254).
std::string spell_line(std::initializer_list<std::pair<int, std::string>> set) {
    std::vector<std::string> cols(237, "0");
    for (int i = 1; i <= 8; ++i) cols[static_cast<std::size_t>(i)].clear();
    for (int i = 86; i <= 97; ++i) cols[static_cast<std::size_t>(i)] = "254";
    for (const auto& [c, v] : set) cols[static_cast<std::size_t>(c)] = v;
    std::string line;
    for (std::size_t i = 0; i < cols.size(); ++i) line += (i ? "^" : "") + cols[i];
    return line;
}

} // namespace

TEST_CASE("AllowedToAttack: below level 6 a detrimental spell is refused in a newbie zone (EQWorldData::IsNewbieZone)") {
    hailstone::game::SpellTable table;
    REQUIRE(table.parse(spell_line({{0, "300"}, {1, "Bolt"}, {83, "0"}})) == 1);
    hailstone::game::WorldState world;
    world.player_id = 1;
    for (std::uint32_t id : {1u, 2u}) {
        auto& s = world.spawns[id];
        s.id = id;
        s.race = 1;
        s.level = 3;
        s.pvp = 1;
    }
    hailstone::game::AttackCheckInput in;
    in.world = &world;
    in.spells = &table;
    in.target_id = 2;
    in.spell = 300;
    in.rules.pvp_rules = 6; // the level rules alone
    in.zone = 1;            // qeynos, a newbie zone
    CHECK_FALSE(hailstone::game::allowed_to_attack(in));
    in.zone = 1 | (5u << 16); // an instance of it: the low 15 bits name the zone
    CHECK_FALSE(hailstone::game::allowed_to_attack(in));
    in.zone = 0x3a; // crushbone
    CHECK(hailstone::game::allowed_to_attack(in));
    // At level 6 both, the zone does not matter.
    world.spawns[1].level = world.spawns[2].level = 6;
    in.zone = 1;
    CHECK(hailstone::game::allowed_to_attack(in));
}

namespace {
// Triangles of a horizontal slab at height h over [x0,x1] x [y0,y1].
void slab(hailstone::assets::Mesh& m, float x0, float x1, float y0, float y1, float h) {
    auto base = static_cast<std::uint32_t>(m.vertices.size());
    for (auto [x, y] : {std::pair{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}) {
        hailstone::assets::Vertex v;
        v.position = {x, y, h};
        m.vertices.push_back(v);
    }
    for (std::uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u}) m.indices.push_back(base + i);
}
} // namespace

TEST_CASE("CanSee: the sight line is position to position, as the client's CanIHit (Seru on his platform)") {
    using namespace hailstone;
    // Seru (race 236, a huge model): melee range 17.25 (abilities melee_range), 7.53 away. The platform top is z=10;
    // a rail 6.5 over it (z=16.5) runs between the two.
    game::mechanics::SkillActor me, seru;
    me.melee_radius = 1.0f; // a human player's
    seru.melee_radius = 6.0f;
    seru.scale = 4.0f;
    seru.avatar_height = 12.0f;
    CHECK(game::mechanics::melee_range(&me, &seru) > 7.53f);

    assets::Mesh m;
    slab(m, 0, 100, 0, 100, 10);   // the platform
    slab(m, 45.5f, 50, 0, 100, 16.5f); // the rail overhead
    m.materials.push_back({});
    m.materials[0].frames = {"x.bmp"};
    m.parts.push_back({0, static_cast<std::uint32_t>(m.indices.size()), 0});
    assets::Zone zone;
    zone.terrain.push_back(m);
    const auto mesh = game::CollisionMesh::build(zone);

    const glm::vec3 player(45.0f, 50.0f, 13.75f);       // standing on the platform
    const glm::vec3 seru_at(52.53f, 50.0f, 14.0f);     // 7.53 away, his own z
    const auto seg = game::can_see_segment(player, 1, seru_at);
    CHECK(seg.from == player);
    CHECK(seg.to == seru_at);
    CHECK(mesh.line_of_sight(seg.from, seg.to));
    // the camera eye (7.44 over the feet) down to the target drawn at his feet crosses the rail: the old, refused line
    CHECK_FALSE(mesh.line_of_sight(player + glm::vec3(0, 0, 3.69f), seru_at + glm::vec3(0, 0, -4.0f)));
    // a wall between them still refuses
    CHECK_FALSE(mesh.line_of_sight(player, {52.53f, 50.0f, 5.0f}));
    // races 8, 11 and 12 look from 1 higher
    CHECK(game::can_see_segment(player, 8, seru_at).from.z == doctest::Approx(14.75f));
    CHECK(game::can_see_segment(player, 12, seru_at).from.z == doctest::Approx(14.75f));
    CHECK(game::can_see_segment(player, 1, seru_at).from.z == doctest::Approx(13.75f));
}
