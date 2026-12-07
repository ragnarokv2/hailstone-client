#pragma once

// MacroQuest's classic .mac macros: the interpreter. A macro is text read once into lines, then run a bounded
// number of lines each pulse (MQ's turbo), so it never blocks the client. Every ${...} in a line goes through the TLO
// layer (mq/parse.h) with the macro's own variables answered first (Context::macro_var); a line that is not a macro
// command is handed to the client as a typed command. Arithmetic is mq/calc.h, events are mq/event_pattern.h.
//
// The language follows MacroQuest's (docs.macroquest.org, "Macro commands" and "Macro language"), used as the
// specification and written for this client:
//  - Sub Main / Sub Name(params), /call, /return, ${Macro.Return}, Param0 ... and the declared names;
//  - /declare name[dims] type scope value (string int int64 float bool byte timer; local outer global), /varset,
//    /varcalc, /deletevar;
//  - /if (cond) { } else /if (cond) { } else { }, and /if (cond) /command; /while (cond) { }; /for i a to b [step s]
//    ... /next i; /goto :label; /delay N[s|m|h] [${condition}]; /doevents [name|flush]; #event Name "text #1#" with
//    Sub Event_Name(Line, ...); #include; #turbo [n]; /noparse; /end, /endmacro;
//  - | starts a comment (outside [], quotes and ${}).
// Not here (docs/plugins.md "MacroQuest macros"): #chat, #define, #bind, #warning and the other # lines (read and
// ignored), /bind, /break and /continue, /mqlog, /ini, /call with a macro name, /endmacro's "kill all" forms.
// Differences are noted where they are in the code.

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "mq/tlo.h"

namespace hailstone::mq {

// Lines a macro runs in one pulse (MQ's default turbo is 20); #turbo [n] raises it, never past kMaxTurbo.
inline constexpr int kDefaultTurbo = 20;
inline constexpr int kMaxTurbo = 200;
inline constexpr int kMaxMacroCalls = 100;   // nested /call depth
inline constexpr std::size_t kMaxMacroEvents = 64; // chat lines waiting for /doevents
inline constexpr std::size_t kMaxMacroLine = 1024;  // a chat line longer than this is not queued
inline constexpr std::size_t kMaxMacroArray = 100000;
inline constexpr int kMaxIncludeDepth = 8;

struct MacroVar {
    enum class Type : std::uint8_t { String, Int, Float, Bool, Timer } type = Type::String;
    enum class Scope : std::uint8_t { Local, Outer, Global } scope = Scope::Local;
    std::vector<int> dims;     // an array's sizes (empty: a plain variable)
    std::vector<Value> cells;  // one for a plain variable; a Timer's holds its deadline in `i` and its start in `f`
};
using MacroVars = std::map<std::string, MacroVar, CaseLess>;

// Registers the Macro TLO (Macro.Name, .Return, .Params) and the timer type (${t}, ${t.Value}, ${t.OriginalValue}).
// Safe to call twice.
void register_macro_tlos(Registry& r);

struct MacroEnv {
    const Registry* registry = nullptr;
    std::function<const Context&()> context;
    std::function<void(const std::string&)> echo;  // a chat line (errors)
    std::function<void(const std::string&)> run;   // a command line through the client
    std::function<std::int64_t()> now_ms;          // null: the steady clock
    // The text of an #include, by the name written; nullopt: no such file.
    std::function<std::optional<std::string>(std::string_view name)> include;
    MacroVars* globals = nullptr; // /declare ... global: shared by the macros of a host; null: this macro's own
};

class Macro {
public:
    // Reads `text`; nullptr with the reason in `err` ("name.mac@12: ...") when it does not load.
    static std::unique_ptr<Macro> load(MacroEnv env, std::string name, std::string_view text,
                                       std::vector<std::string> args, std::string* err);
    ~Macro();

    // Runs up to the turbo's lines, or until the macro delays, pauses or ends. Errors are echoed and end it.
    void pulse();
    // A chat line, kept for /doevents (only when the macro has an #event; the oldest are dropped past the limit).
    void queue_chat(std::string_view line);
    void set_paused(bool paused);
    bool paused() const;
    void end(); // ends it at once; nothing runs after
    bool ended() const;
    const std::string& name() const;
    // The variable `name` as ${name[index]} reads it, nullopt when there is none.
    std::optional<Value> variable(std::string_view name, std::string_view index) const;
    // The #event names, and the line counts: for status and the tests.
    std::size_t events() const;
    bool wants_chat() const { return events() > 0; }

    struct Impl;

private:
    explicit Macro(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

} // namespace hailstone::mq
