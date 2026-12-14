#include <doctest/doctest.h>

#include <fstream>
#include <string>
#include <vector>

#include "core/game_dir.h"
#include "assets/texture_overrides.h"
#include "game/eq_names.h"
#include "game/item_icon_pack.h"
#include "game/eq_strings.h"
#include "game/spell_display_name.h"
#include "scratch_dir.h"
#include "game_files.h"

TEST_CASE("eqstr templates fill %n, %Tn and %Bn(type)" * doctest::skip(!hailstone::test::game_dir())) {
    hailstone::game::EqStrings s;
    s.load(*hailstone::test::game_dir());
    REQUIRE(s.loaded());
    std::vector<std::string> args{"1597", "0", "1215"};
    // %T3: argument 3 is an eqstr id (1215 "points"), expanded (FormatEqStrTemplate @0x4e1540).
    CHECK(s.format(410, args) == "You have gained the ability \"Call of Challenge\" at a cost of 0 ability points.");
    // NPC SayString: 554 "%1 says '%T2'" with the inner string's own %3/%4 from the same arguments.
    std::vector<std::string> say{"Rabley Trumend", "1147", "Nmscshoptest", "Iron Ration"};
    // The wording is the folder's (a live install has "%1 says, '%T2'" and other punctuation); every folder fills
    // the same arguments into both strings.
    const std::string said = s.format(554, say);
    CHECK(said.starts_with("Rabley Trumend says"));
    CHECK(said.find("Nmscshoptest") != std::string::npos);
    CHECK(said.find("Iron Ration") != std::string::npos);
    CHECK(said.find('%') == std::string::npos);
    if (hailstone::test::pinned_values("eqstr 554 and 1147 wording"))
        CHECK(said ==
              "Rabley Trumend says 'Hi there Nmscshoptest, just browsing?  Have you seen the Iron Ration I just got in?'");
    CHECK(s.format(999999999, args) == "[999999999] 1597 0 1215");
}

TEST_CASE("sparse server names preserve stock database strings and cannot create spell definitions") {
    using namespace hailstone;
    test::ScratchDir base("dbstr_base"), server("dbstr_server");
    std::ofstream(base.path() / "dbstr_us.txt") << "205^1^Stock ability^\n60001^1^Old title^\n";
    std::ofstream(base.path() / "spell_names.txt") << "60001^Not a server label\n";
    std::ofstream(server.path() / "dbstr_extra.txt") << "60001^1^Server ability^\n60001^4^Server description^\n";
    std::ofstream(server.path() / "spell_names.txt") << "60001^Server spell\n";
    GameDir files(base.path());
    game::EqStrings strings;
    game::SpellTable spells;
    strings.load(files);
    CHECK(game::spell_display_name(strings, spells, 60001).empty());
    files.set_overlay(server.path());
    strings.load(files);
    CHECK(strings.db_string(205, 1) == "Stock ability");
    CHECK(strings.db_string(60001, 1) == "Server ability");
    CHECK(strings.db_string(60001, 4) == "Server description");
    CHECK(game::spell_display_name(strings, spells, 60001) == "Server spell");
    CHECK(spells.get(60001) == nullptr);
    files.set_overlay(std::nullopt);
    strings.load(files);
    CHECK(strings.db_string(60001, 1) == "Old title");
    CHECK(strings.db_string(60001, 4).empty());
    CHECK(game::spell_display_name(strings, spells, 60001).empty());
}

TEST_CASE("a server's skill_names.txt names a skill and falls back to the eqstr") {
    using namespace hailstone;
    test::ScratchDir base("skill_base"), server("skill_server");
    std::ofstream(server.path() / "skill_names.txt") << "78^Sharpshooting\n0^Blunt Hitting\nbad^x\n";
    GameDir files(base.path());
    game::EqStrings strings;
    strings.set(1000, "Stock name");
    strings.load(files);
    strings.set(1000, "Stock name");
    CHECK(strings.skill_name(78, 0) == "[0]"); // no override loaded: the stock behaviour
    files.set_overlay(server.path());
    strings.load(files);
    strings.set(1000, "Stock name");
    CHECK(strings.skill_name(78, 0) == "Sharpshooting");
    CHECK(strings.skill_name(0, 1000) == "Blunt Hitting"); // a stock skill may be renamed
    CHECK(strings.skill_name(1, 1000) == "Stock name");
}

TEST_CASE("a server's class_names.txt names a class and goes away when the file does") {
    using namespace hailstone;
    test::ScratchDir base("class_base"), server("class_server");
    std::ofstream(server.path() / "class_names.txt") << "17^Gunslinger^GUN\n1^Warlord\nbad^x\n99^Nope^NO\n";
    GameDir files(base.path());
    game::EqStrings strings;
    strings.load(files);
    CHECK(game::class_name(17) == "Class 17");
    files.set_overlay(server.path());
    strings.load(files);
    CHECK(game::class_name(17) == "Gunslinger");
    CHECK(game::class_short_name(17) == "GUN");
    CHECK(game::class_name(1) == "Warlord");
    CHECK(game::class_short_name(1) == "WAR"); // no short name: stock
    CHECK(game::class_name(2) == "Cleric");
    files.set_overlay({});
    strings.load(files);
    CHECK(game::class_name(17) == "Class 17");
    CHECK(game::class_name(1) == "Warrior");
}

TEST_CASE("a texture pack's ui/item_icons/<idfile>.png replaces an item's icon, else it stays") {
    using namespace hailstone;
    test::ScratchDir pack("icon_pack");
    std::filesystem::create_directories(pack.path() / "ui" / "item_icons");
    std::ofstream(pack.path() / "ui" / "item_icons" / "it90001.png") << "x";
    assets::texture_overrides().set_folder(pack.path());
    const auto n = game::pack_icon_for("IT90001");
    CHECK(n >= game::kPackIconBase);
    CHECK(game::pack_icon_for("it90001") == n);
    CHECK(game::pack_icon_for("IT10649") == 0);
    CHECK(game::pack_icon_for("../x") == 0);
    REQUIRE(game::pack_icon_path(n));
    CHECK(game::pack_icon_path(n)->filename() == "it90001.png");
    CHECK_FALSE(game::pack_icon_path(1234));
    assets::texture_overrides().set_folder({});
    CHECK(game::pack_icon_for("IT90001") == 0);
}
