// SDK-only integration example. No server identities, credentials or content IDs are embedded.
#include "hailstone_plugin.h"
#include "hailstone_byte_io.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <exception>
#include <span>
#include <string_view>
#include <vector>

HAILSTONE_PLUGIN

namespace {
using U32 = std::uint32_t;
using Combo = std::array<U32, 6>; // expansions, race, class, deity, allocation, start zone
constexpr U32 kClass = 17;
constexpr std::uint16_t kCreationTablesRoF2 = 0x6773;

// Set these in the provider's own configuration, never in a public copy of this example.
// Matching BOTH fields here is a conservative local opt-in, not authentication. The provider can
// replace it with its verified server-announcement check before enabling this code.
constexpr std::string_view kLoginHost, kWorld;
constexpr std::array<Combo, 0> kApprovedRows{}; // rows supplied/verified by the world operator

bool own_world() {
    if (kLoginHost.empty() || kWorld.empty() || !HAILSTONE_HOST_HAS(host, server_info)) return false;
    HailstoneServer server{};
    server.size = sizeof(server);
    return host->server_info(host->host, &server) && kLoginHost == server.host && kWorld == server.world;
}

// Replace with the provider's per-session "extended creation enabled" announcement, not an identity check.
bool verified_create_offer() { return false; }

bool allowed_race(U32 race) { return race == 1 || race == 7 || race == 8 || race == 12; }

// Reuse only allocation IDs that the world supplies. Do not infer a deity, city, stats or
// expansion rule from another class. The world must accept every configured tuple.
void add_rows(HailstonePacket& packet, std::span<const Combo> approved) {
    if (approved.empty() || !HAILSTONE_HOST_HAS(host, resize_packet)) return;
    hailstone::ByteReader r(packet.data, packet.size);
    r.skip(1);
    const U32 count = r.le<U32>();
    if (count > r.remaining() / 60) return;
    std::vector<U32> allocations;
    for (U32 i = 0; i < count; ++i) {
        allocations.push_back(r.le<U32>());
        r.skip(56);
    }
    const auto prefix = std::span(reinterpret_cast<const std::byte*>(packet.data), r.position());
    const U32 rows = r.le<U32>();
    if (r.remaining() / 24 != rows || r.remaining() % 24 != 0) return;
    std::vector<Combo> existing(rows);
    for (auto& row : existing)
        for (auto& field : row) field = r.le<U32>();
    if (std::any_of(existing.begin(), existing.end(), [](const auto& row) { return row[2] == kClass; }))
        return; // the world's own extended list takes precedence

    for (const auto& row : approved)
        if (row[2] == kClass && allowed_race(row[1]) &&
            std::find(allocations.begin(), allocations.end(), row[4]) != allocations.end() &&
            std::find(existing.begin(), existing.end(), row) == existing.end())
            existing.push_back(row);

    if (existing.size() == rows) return;
    hailstone::ByteWriter out;
    out.bytes(prefix);
    out.le(static_cast<U32>(existing.size()));
    for (const auto& row : existing)
        for (const auto field : row) out.le(field);
    auto bytes = out.take();
    if (host->resize_packet(host->host, &packet, bytes.size()))
        std::memcpy(packet.data, bytes.data(), bytes.size());
}

void install_name() {
    if (HAILSTONE_HOST_HAS(host, set_class_name) && own_world())
        host->set_class_name(host->host, kClass, "Gunslinger", "GUN");
}
} // namespace

HAILSTONE_EXPORT void SetGameState(int) { install_name(); }

HAILSTONE_EXPORT int OnPacket(int stream, int direction, HailstonePacket* packet) {
    if (!packet || stream != HAILSTONE_STREAM_WORLD || direction != HAILSTONE_IN ||
        packet->opcode != kCreationTablesRoF2 || !own_world()) return 0;
    install_name();
    try {
        if (verified_create_offer()) add_rows(*packet, kApprovedRows);
    } catch (const std::exception&) {
        // Leave malformed packets unchanged for the normal decoder.
    }
    return 0;
}
