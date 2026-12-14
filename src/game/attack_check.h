#pragma once

// The client's view of PlayerZoneClient::AllowedToAttack
// (game/mechanics/attack_rules.h, vector-checked) for the spawns it knows:
// CanIHit's melee check (spell -1) and the cast checks.
//
// What the client cannot know is taken as follows (docs/unknowns.md
// "Abilities"): other spawns' BodyWet and InPvPArea are 0 (only the
// player's own BodyWet is known); EQWorldData::IsNewbieZone is false; a
// vehicle race (vtable +0x50, the race data's flag) is a boat race (72, 73,
// 141); 0x59f730 (a target's PcClient owner) is non-null for player
// spawns; the level-capped character flag is never set.

#include <cstdint>
#include <functional>
#include <string>

#include <glm/vec3.hpp>

#include "game/mechanics/attack_rules.h"

namespace hailstone::game {

struct WorldState;
class SpellTable;

struct AttackCheckInput {
    const WorldState* world = nullptr;
    const SpellTable* spells = nullptr;
    std::uint32_t target_id = 0;
    std::int32_t spell = mechanics::kMeleeAttack;
    std::uint8_t my_level = 0;       // the player's level (the profile's)
    // The zone every known spawn is in (their Zone +0x210): the zone id, the instance in the high 16 bits, as the
    // client's other zone dwords (DoTeleportB's); IsNewbieZone keeps the low 15 bits of one above 1000.
    std::uint32_t zone = 0;
    mechanics::AttackRules rules;    // the server's PvP rule set (OP_NewZone / world) and the duel
    std::function<bool(const std::string& name)> self_or_group_member;
};

// AllowedToAttack(target, spell) with the local player as `self`.
bool allowed_to_attack(const AttackCheckInput& in);

// The segment PlayerBase::CanSee (FUN_008d0520 -> FUN_008d0300 @0x8d0300) tests against the zone for "You can't hit
// them from here" (CanIHit's eqstr 123): from the caster's position (z + 1 for races 8, 11 and 12) to the target's
// position, both as the spawns' own coordinates. Not from the camera's eye to a point above the drawn feet: a large
// target on a platform is hit by the stock client but its eye-to-feet line ran through the platform's rim.
struct SightSegment {
    glm::vec3 from, to;
};
SightSegment can_see_segment(const glm::vec3& me, std::uint16_t my_race, const glm::vec3& target);

} // namespace hailstone::game
