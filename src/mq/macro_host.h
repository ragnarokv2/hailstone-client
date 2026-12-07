#pragma once

// MacroQuest's .mac macros in the client: /macro <name> [args] (alias /mac) runs scripts/macros/<name>.mac, /endmacro
// stops it, /mqpause pauses and resumes it. One macro runs at a time, as in MQ. The interpreter is mq/macro.h; this
// is its host, as ScriptHost is the Lua scripts': the commands, the files, the server's rules and the chat lines.
//
// The server decides what runs, as for scripts (plugin/policy.h, its hailstone.cfg): a macro and each file it
// #includes is held to the rules for the player's own scripts (the server's [scripts] player_caps), and runs with no
// more than the capabilities they grant, whatever starts it. The commands a macro sends are checked against them like
// a script's (mq/commands.h). A server's own macros are not shipped (docs/plugins.md "MacroQuest macros").

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "mq/macro.h"
#include "plugin/hooks.h"
#include "plugin/policy.h"

namespace hailstone::mq {

struct MacroHostEnv {
    plugin::Hooks* hooks = nullptr;
    const plugin::Policy* policy = nullptr;
    Registry* registry = nullptr; // the Macro TLO is added to it
    std::function<const Context&()> context;
    std::function<void(const std::string& text)> print; // a chat line
    std::function<void(const std::string& line)> run;   // a command line through the client
    std::vector<std::filesystem::path> dirs;            // where macros are looked for, in order (scripts/macros/)
    std::function<std::int64_t()> now_ms;               // null: steady
};

class MacroHost {
public:
    explicit MacroHost(MacroHostEnv env);
    ~MacroHost();
    MacroHost(const MacroHost&) = delete;
    MacroHost& operator=(const MacroHost&) = delete;

    // /macro: false with the reason when it cannot start. Ends the macro that runs.
    bool run(const std::string& name, const std::vector<std::string>& args, std::string* why = nullptr);
    bool stop();
    bool pause(std::optional<bool> paused = {}); // false: no macro runs
    bool running() const;
    std::string running_name() const;
    // The macros on disk, lower case, sorted.
    std::vector<std::string> list() const;
    // After the server's rules changed: the macro they no longer allow ends; the others' capabilities are updated.
    void policy_changed();

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

} // namespace hailstone::mq
