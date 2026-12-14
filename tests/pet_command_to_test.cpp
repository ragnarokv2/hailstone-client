// GameConnection::pet_command_to: a command for chosen pets of several (NMS), against the mock server's zone link.
#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "mock_server/harness.h"
#include "net/packet_io.h"
#include "net/pet_packets.h"
#include "net/zone_packets.h"

using namespace hailstone;
using namespace hailstone::net;
using namespace hailstone::test;

namespace {

// What the zone server got after `from`, as "T<id>" (a target) and "C<command>:<target>" (a pet command).
std::vector<std::string> sent_since(const Rig& rig, std::size_t from) {
    std::vector<std::string> out;
    for (std::size_t i = from; i < rig.server.zone_log.size(); ++i) {
        const AppPacket& p = rig.server.zone_log[i];
        if (is_op(p, Op::TargetMouse)) {
            if (auto id = decode_target(p)) out.push_back("T" + std::to_string(*id));
        } else if (is_op(p, Op::PetCommands)) {
            if (auto c = decode_pet_command(p)) out.push_back("C" + std::to_string(c->command) + ":" + std::to_string(c->target));
        }
    }
    return out;
}

} // namespace

TEST_CASE("multi-pet: a command goes to the chosen pets one by one, the focus and the target put back") {
    Rig rig;
    REQUIRE(rig.to_zone());
    auto& conn = rig.conn;
    auto& world = conn.world_for_test();
    for (std::uint32_t id : {7001u, 7002u, 7003u, 7010u}) {
        game::Spawn s;
        s.id = id;
        s.name = id == 7010 ? "a_rat" : "Pet" + std::to_string(id);
        s.is_npc = true;
        world.spawns[id] = s;
    }
    conn.set_pet_list({{7001, 13}, {7002, 11}, {7003, 15}}); // 7001 is the focused one
    REQUIRE(conn.pets().focused == 7001);
    conn.set_target(7010);
    REQUIRE(rig.until([&] { return rig.server.zone_log.size() > 0 && !sent_since(rig, 0).empty() && sent_since(rig, 0).back() == "T7010"; }));
    const auto settle = [&](std::size_t from, std::size_t want) {
        return rig.until([&] { return sent_since(rig, from).size() >= want; });
    };

    // One pet, not the focused one: it is targeted, commanded, and the focus and the target go back.
    std::size_t from = rig.server.zone_log.size();
    conn.pet_command_to({7002}, "taunt on");
    REQUIRE(settle(from, 4));
    CHECK(sent_since(rig, from) == std::vector<std::string>{"T7002", "C13:0", "T7001", "T7010"});

    // All of them: an attack carries the player's target, which is not changed.
    from = rig.server.zone_log.size();
    conn.pet_command_to({7001, 7002, 7003}, "attack");
    REQUIRE(settle(from, 8));
    CHECK(sent_since(rig, from) ==
          std::vector<std::string>{"T7001", "C2:7010", "T7002", "C2:7010", "T7003", "C2:7010", "T7001", "T7010"});
    CHECK(conn.target() == 7010);

    // The focused pet alone ends with the target only.
    from = rig.server.zone_log.size();
    conn.pet_command_to({7001}, "back off");
    REQUIRE(settle(from, 3));
    CHECK(sent_since(rig, from) == std::vector<std::string>{"T7001", "C28:0", "T7010"});

    // A spawn that is no listed pet of the player's, a word that is no command and an attack with only a pet
    // targeted send nothing.
    from = rig.server.zone_log.size();
    conn.pet_command_to({7010}, "taunt on");
    conn.pet_command_to({7001}, "dance");
    conn.set_target(7002);
    conn.pet_command_to({7001}, "attack");
    rig.run_for(std::chrono::milliseconds(150));
    CHECK(sent_since(rig, from) == std::vector<std::string>{"T7002"});
}
