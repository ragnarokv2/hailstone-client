// mq/macro.h: MacroQuest's classic .mac macros (parser, interpreter, events), over the TLO layer with a fake TLO.
#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "mq/calc.h"
#include "mq/macro.h"
#include "mq/macro_host.h"
#include "mq/parse.h"
#include "mq/tlo.h"
#include "plugin/hooks.h"
#include "plugin/policy.h"
#include "scratch_dir.h"

using namespace hailstone;
using Lines = std::vector<std::string>;

namespace {

// A macro run against a registry with Math.Calc, the Macro TLO and a fake `Fake` TLO whose members the test sets.
struct Rig {
    mq::Registry reg;
    mq::Context ctx;
    Lines sent, said;
    std::int64_t now = 1000;
    bool ready = false;
    int fake_value = 7;
    std::map<std::string, std::string> files;
    std::unique_ptr<mq::Macro> macro;
    std::string load_error;

    Rig() {
        mq::register_macro_tlos(reg);
        // Math.Calc as the game's TLO gives it (a float over mq/calc.h); the game's own TLOs are tlo_game.cpp's.
        mq::Type& math = reg.type("math");
        math.members["Calc"] = [](const mq::Context&, const mq::Value&, std::string_view index) {
            const auto v = mq::calculate(index);
            return v ? mq::Value::number(*v) : mq::Value::nil();
        };
        const mq::Type* mt = &math;
        reg.add_tlo("Math", [mt](const mq::Context&, std::string_view) { return mq::Value::object(mt, 0); });
        mq::Type& fake = reg.type("fake");
        fake.members["Ready"] = [this](const mq::Context&, const mq::Value&, std::string_view) {
            return mq::Value::boolean(ready);
        };
        fake.members["Value"] = [this](const mq::Context&, const mq::Value&, std::string_view) {
            return mq::Value::integer(fake_value);
        };
        const mq::Type* ft = &fake;
        reg.add_tlo("Fake", [ft](const mq::Context&, std::string_view) { return mq::Value::object(ft, 0); });
        ctx.registry = &reg;
    }

    bool load(const std::string& text, std::vector<std::string> args = {}) {
        mq::MacroEnv env;
        env.registry = &reg;
        env.context = [this]() -> const mq::Context& { return ctx; };
        env.echo = [this](const std::string& t) { said.push_back(t); };
        env.run = [this](const std::string& l) { sent.push_back(l); };
        env.now_ms = [this] { return now; };
        env.include = [this](std::string_view n) -> std::optional<std::string> {
            auto it = files.find(std::string(n));
            if (it == files.end()) return std::nullopt;
            return it->second;
        };
        macro = mq::Macro::load(env, "t", text, std::move(args), &load_error);
        return macro != nullptr;
    }
    // Pulses until the macro ends or `max` frames pass.
    int run(const std::string& text, std::vector<std::string> args = {}, int max = 50) {
        REQUIRE_MESSAGE(load(text, std::move(args)), load_error);
        int n = 0;
        while (!macro->ended() && n < max) {
            macro->pulse();
            ++n;
        }
        return n;
    }
};

} // namespace

TEST_CASE("macro: Sub Main, declare, varset and ${} through the TLO layer") {
    Rig r;
    r.run("Sub Main\n"
          "  /declare n int local 5\n"
          "  /declare s string local hello world\n"
          "  /declare f float local 1.5\n"
          "  /declare b bool local TRUE\n"
          "  /varset n ${Math.Calc[${n}*2]}\n"
          "  /echo ${s} ${n} ${f} ${b} ${Fake.Value} ${s.Length}\n"
          "  /varcalc n ${n}+1\n"
          "  /echo n=${n} ${Macro.Name}\n"
          "/return\n");
    REQUIRE(r.sent.size() == 2);
    CHECK(r.sent[0] == "/echo hello world 10 1.50 TRUE 7 11");
    CHECK(r.sent[1] == "/echo n=11 t");
    CHECK(r.said.empty());
}

TEST_CASE("macro: other lines go out as typed commands, comments and blank lines are skipped") {
    Rig r;
    r.run("| a comment\n"
          "#turbo 40\n"
          "\n"
          "Sub Main\n"
          "  /cast 3 | the third gem\n"
          "  /beep\n"
          "  /if (1 || 0) /echo or\n"
          "  /noparse /echo ${literal}\n"
          "  /target npc\n");
    CHECK(r.sent == Lines{"/cast 3", "/echo or", "/noparse /echo ${literal}", "/target npc"});
}

TEST_CASE("macro: /call, /return, ${Macro.Return}, parameters and implicit return") {
    Rig r;
    r.run("Sub Main(int start, string label)\n"
          "  /echo ${start} ${label} ${Param0} ${Param1} ${Macro.Params}\n"
          "  /call Add 2 3\n"
          "  /echo sum ${Macro.Return}\n"
          "  /call Quiet \"two words\" x\n"
          "  /echo quiet ${Macro.Return}\n"
          "/return done\n"
          "Sub Add(int a, int b)\n"
          "  /varcalc a ${a}+${b}\n"
          "  /return ${a}\n"
          "Sub Quiet(string w)\n"
          "  /echo ${w} ${Param1}\n",
          {"7", "tag"});
    CHECK(r.sent == Lines{"/echo 7 tag 7 tag 2", "/echo sum 5", "/echo two words x", "/echo quiet NULL"});
    CHECK(r.macro->ended());
}

TEST_CASE("macro: variable scopes - local stays in its Sub, outer reaches the callees, global is shared") {
    Rig r;
    r.run("Sub Main\n"
          "  /declare mine int local 1\n"
          "  /declare shared int outer 2\n"
          "  /declare everyone int global 3\n"
          "  /call Inner\n"
          "  /echo ${mine} ${shared} ${everyone}\n"
          "/return\n"
          "Sub Inner\n"
          "  /echo ${mine} ${shared} ${everyone}\n"
          "  /varset shared 20\n"
          "  /varset everyone 30\n"
          "/return\n");
    CHECK(r.sent == Lines{"/echo NULL 2 3", "/echo 1 20 30"});
}

TEST_CASE("macro: /if chain with else block") {
    Rig r;
    r.run("Sub Main\n"
          "  /declare i int local 0\n"
          "  /for i 1 to 4\n"
          "    /if (${i} == 1) {\n"
          "      /echo one\n"
          "    } else /if (${i} == 2) {\n"
          "      /echo two\n"
          "      /if (${i} > 1) {\n"
          "        /echo inner\n"
          "      }\n"
          "    } else {\n"
          "      /echo other${i}\n"
          "    }\n"
          "    /if (${i} > 3) /echo big\n"
          "  /next i\n"
          "  /echo after ${i}\n"
          "/return\n");
    CHECK(r.sent == Lines{"/echo one", "/echo two", "/echo inner", "/echo other3", "/echo other4", "/echo big",
                          "/echo after 5"});
}

TEST_CASE("macro: /for with step and negative step, /while, /goto and labels") {
    Rig r;
    r.run("Sub Main\n"
          "  /declare i int local\n"
          "  /declare w int local 0\n"
          "  /for i 1 to 7 step 3\n"
          "    /echo up${i}\n"
          "  /next i\n"
          "  /for i 3 to 1 step -1\n"
          "    /echo down${i}\n"
          "  /next i\n"
          "  /for i 5 to 1\n"
          "    /echo never\n"
          "  /next i\n"
          "  /while (${w} < 3) {\n"
          "    /varcalc w ${w}+1\n"
          "    /echo w${w}\n"
          "  }\n"
          "  /goto :skip\n"
          "  /echo skipped\n"
          ":skip\n"
          "  /echo end\n"
          "/return\n");
    CHECK(r.sent == Lines{"/echo up1", "/echo up4", "/echo up7", "/echo down3", "/echo down2", "/echo down1",
                          "/echo w1", "/echo w2", "/echo w3", "/echo end"});
}

TEST_CASE("macro: arrays, timers and the nested ${} index") {
    Rig r;
    r.run("Sub Main\n"
          "  /declare a[3] int local 4\n"
          "  /declare g[2,2] string local x\n"
          "  /declare k int local 2\n"
          "  /declare t timer local 5s\n"
          "  /varset a[${k}] 9\n"
          "  /varset g[2,1] y\n"
          "  /echo ${a[1]} ${a[2]} ${a[${k}]} ${g[2,1]} ${g[1,2]} ${a[4]}\n"
          "  /echo ${t} ${t.OriginalValue}\n"
          "  /delay 2s\n"
          "  /echo ${t.Value}\n"
          "/return\n");
    r.macro->pulse(); // runs to the delay
    CHECK(r.sent == Lines{"/echo 4 9 9 y x NULL", "/echo 50 50"});
    r.now += 2000;
    r.macro->pulse();
    CHECK(r.sent.back() == "/echo 30");
}

TEST_CASE("macro: /delay waits its time, in tenths by default, and ends early on its condition") {
    Rig r;
    REQUIRE(r.load("Sub Main\n"
                   "  /echo a\n"
                   "  /delay 10\n"
                   "  /echo b\n"
                   "  /delay 5s ${Fake.Ready}\n"
                   "  /echo c\n"
                   "  /delay 1m\n"
                   "  /echo d\n"
                   "/return\n"));
    r.macro->pulse();
    CHECK(r.sent == Lines{"/echo a"});
    r.now += 999;
    r.macro->pulse();
    CHECK(r.sent.size() == 1);
    r.now += 1; // 10 tenths of a second
    r.macro->pulse();
    CHECK(r.sent == Lines{"/echo a", "/echo b"});
    r.now += 100;
    r.macro->pulse();
    CHECK(r.sent.size() == 2); // 5s not over, the condition is false
    r.ready = true;
    r.macro->pulse();
    CHECK(r.sent == Lines{"/echo a", "/echo b", "/echo c"});
    r.now += 59999;
    r.macro->pulse();
    CHECK(r.sent.size() == 3);
    r.now += 1;
    r.macro->pulse();
    CHECK(r.sent.back() == "/echo d");
    CHECK(r.macro->ended());
}

TEST_CASE("macro: #event and /doevents call Sub Event_Name with the line and its #n# parts") {
    Rig r;
    REQUIRE(r.load("#event Slain \"You have slain #1#!\"\n"
                   "#event Tell \"#1# tells you, '#2#'\"\n"
                   "Sub Main\n"
                   "  /doevents\n"
                   "  /echo first pass\n"
                   "  /delay 1\n"
                   "  /doevents Tell\n"
                   "  /echo second pass\n"
                   "  /delay 1\n"
                   "  /doevents flush\n"
                   "  /doevents\n"
                   "  /echo end\n"
                   "/return\n"
                   "Sub Event_Slain(Line, Who)\n"
                   "  /echo slain ${Who} [${Line}]\n"
                   "/return\n"
                   "Sub Event_Tell(Line, From, Text)\n"
                   "  /echo tell ${From}: ${Text}\n"
                   "/return\n"));
    CHECK(r.macro->wants_chat());
    r.macro->queue_chat("You have slain a rat!");
    r.macro->queue_chat("Bob tells you, 'hi'");
    r.macro->queue_chat("unrelated line");
    r.macro->pulse();
    CHECK(r.sent == Lines{"/echo slain a rat [You have slain a rat!]", "/echo tell Bob: hi", "/echo first pass"});
    r.macro->queue_chat("You have slain a gnoll!");
    r.macro->queue_chat("Ann tells you, 'yo'");
    r.now += 100;
    r.macro->pulse();
    // /doevents Tell takes only the tell; the slain line waits for the next /doevents (flushed below)
    CHECK(r.sent.size() == 5);
    CHECK(r.sent[3] == "/echo tell Ann: yo");
    r.now += 100;
    r.macro->pulse();
    CHECK(r.sent.back() == "/echo end");
    CHECK(r.sent.size() == 6);
}

TEST_CASE("macro: the macro runs a bounded number of lines per frame and never blocks") {
    Rig r;
    REQUIRE(r.load("Sub Main\n"
                   "  /declare n int local 0\n"
                   "  /while (1) {\n"
                   "    /varcalc n ${n}+1\n"
                   "    /if (${n} == 1000) /end\n"
                   "  }\n"
                   "/return\n"));
    r.macro->pulse();
    CHECK_FALSE(r.macro->ended());
    const auto n = r.macro->variable("n", {});
    REQUIRE(n.has_value());
    CHECK(n->i > 0);
    CHECK(n->i <= mq::kDefaultTurbo);
    int frames = 1;
    while (!r.macro->ended() && frames < 1000) {
        r.macro->pulse();
        ++frames;
    }
    CHECK(r.macro->ended());
    CHECK(frames > 50);
    CHECK(r.said.empty());

    Rig fast;
    REQUIRE(fast.load("#turbo 200\nSub Main\n  /declare n int local 0\n  /while (1) {\n    /varcalc n ${n}+1\n  }\n"));
    fast.macro->pulse();
    CHECK(fast.macro->variable("n", {})->i > mq::kDefaultTurbo);
}

TEST_CASE("macro: errors name the file and line, and end the macro") {
    {
        Rig r;
        r.run("Sub Main\n  /echo ok\n  /call Nowhere\n  /echo no\n/return\n");
        CHECK(r.sent == Lines{"/echo ok"});
        REQUIRE(r.said.size() == 2);
        CHECK(r.said[0].find("Nowhere") != std::string::npos);
        CHECK(r.said[1] == "[Macro] t.mac@3 (main): /call Nowhere");
        CHECK(r.macro->ended());
    }
    {
        Rig r;
        r.run("Sub Main\n  /goto :nope\n/return\n");
        REQUIRE(r.said.size() == 2);
        CHECK(r.said[1].find("t.mac@2") != std::string::npos);
    }
    {
        Rig r;
        r.run("Sub Main\n  /varset ghost 1\n/return\n");
        REQUIRE(r.said.size() == 2);
        CHECK(r.said[0].find("ghost") != std::string::npos);
    }
    // Load errors: the reason carries the file and line.
    Rig r;
    CHECK_FALSE(r.load("Sub Main\n  /if (1) {\n  /echo x\n/return\n"));
    CHECK(r.load_error == "t.mac@2: the block is never closed");
    CHECK_FALSE(r.load("Sub Other\n/return\n"));
    CHECK(r.load_error == "t.mac: no Sub Main");
    CHECK_FALSE(r.load("Sub Main\n  }\n"));
    CHECK(r.load_error == "t.mac@2: unexpected }");
    CHECK_FALSE(r.load("#event X \"y\"\nSub Main\n/return\n"));
    CHECK(r.load_error == "t.mac: #event X needs Sub Event_X");
    CHECK_FALSE(r.load("#include missing.inc\nSub Main\n/return\n"));
    CHECK(r.load_error == "t.mac@1: cannot read #include missing.inc");
}

TEST_CASE("macro: #include brings in the Subs of another file once") {
    Rig r;
    r.files["util.inc"] = "Sub Twice(int x)\n  /return ${Math.Calc[${x}*2]}\n/return\n";
    r.run("#include util.inc\n#include util.inc\nSub Main\n  /call Twice 4\n  /echo ${Macro.Return}\n");
    REQUIRE(r.sent.size() == 1);
    CHECK(r.sent[0] == "/echo 8.00"); // Math.Calc is a float: the TLO layer's text
    // An error inside the include names it.
    r.files["bad.inc"] = "Sub Bad\n  /goto :nowhere\n/return\n";
    r.said.clear();
    r.run("#include bad.inc\nSub Main\n  /call Bad\n");
    REQUIRE(r.said.size() == 2);
    CHECK(r.said[1].find("bad.inc@2") != std::string::npos);
}

TEST_CASE("macro: pause, end, and chat is queued only for a macro with events") {
    Rig r;
    REQUIRE(r.load("Sub Main\n  /echo a\n  /delay 1\n  /echo b\n"));
    CHECK_FALSE(r.macro->wants_chat());
    r.macro->set_paused(true);
    r.macro->pulse();
    CHECK(r.sent.empty());
    r.macro->set_paused(false);
    r.macro->pulse();
    CHECK(r.sent.size() == 1);
    r.macro->end();
    r.now += 1000;
    r.macro->pulse();
    CHECK(r.sent.size() == 1);
    CHECK(r.macro->ended());
}

TEST_CASE("macro host: /macro runs scripts/macros/<name>.mac, /mqpause and /endmacro, under the server's rules") {
    test::ScratchDir tmp("macro_host");
    const auto dir = tmp.path() / "macros";
    std::filesystem::create_directories(dir);
    const auto write = [&](const std::string& file, const std::string& text) {
        std::ofstream(dir / file, std::ios::binary) << text;
    };
    write("hello.mac", "#include shared.inc\nSub Main(a, b)\n  /echo ${a} ${b}\n  /call Shared\n  /delay 1\n  /echo late\n");
    write("shared.inc", "Sub Shared\n  /echo shared\n/return\n");

    plugin::Hooks hooks;
    plugin::Policy policy;
    plugin::Rules rules; // no hailstone.cfg: no rules, everything runs
    policy.set(rules);
    mq::Registry reg;
    mq::Context ctx;
    ctx.registry = &reg;
    Lines sent, said;
    std::int64_t now = 0;
    mq::MacroHostEnv env;
    env.hooks = &hooks;
    env.policy = &policy;
    env.registry = &reg;
    env.context = [&]() -> const mq::Context& { return ctx; };
    env.print = [&](const std::string& t) { said.push_back(t); };
    env.run = [&](const std::string& l) { sent.push_back(l); };
    env.dirs = {dir};
    env.now_ms = [&] { return now; };
    mq::MacroHost host(env);
    const auto type = [&](std::string line) { return hooks.command(line); };

    CHECK(host.list() == std::vector<std::string>{"hello"});
    CHECK(type("/mac nothere"));
    CHECK(said.back() == "[Macro] no macro named nothere");
    CHECK(type("/macro ../hello"));
    CHECK(said.back() == "[Macro] no macro named ../hello");
    CHECK_FALSE(host.running());

    CHECK(type("/macro Hello one \"two words\""));
    CHECK(host.running());
    CHECK(host.running_name() == "hello");
    hooks.pulse();
    CHECK(sent == Lines{"/echo one two words", "/echo shared"});
    CHECK(type("/mqpause"));
    now += 1000;
    hooks.pulse();
    CHECK(sent.size() == 2); // paused
    CHECK(type("/mqpause off"));
    hooks.pulse();
    CHECK(sent.back() == "/echo late");
    CHECK_FALSE(host.running()); // fell off the end of Main
    CHECK(said.back() == "[Macro] hello ended");

    CHECK(type("/mac hello x y"));
    CHECK(type("/endmacro"));
    CHECK_FALSE(host.running());
    CHECK(type("/endmacro"));
    CHECK(said.back() == "[Macro] no macro is running");

    // The server's rules: the player's own scripts may not run, or only read.
    rules.configured = true;
    rules.player_script_caps = 0;
    policy.set(rules);
    CHECK_FALSE(host.run("hello", {}));
    CHECK(said.back().find("hello may not run") != std::string::npos);
    rules.player_script_caps = plugin::kCapRead | plugin::kCapEvents;
    policy.set(rules);
    CHECK(host.run("hello", {}));
    CHECK(said.back().find("read,events") != std::string::npos);
    rules.player_script_caps = 0;
    policy.set(rules);
    host.policy_changed();
    CHECK_FALSE(host.running());
}
