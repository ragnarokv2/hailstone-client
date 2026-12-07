#include "mq/macro_host.h"

#include <algorithm>
#include <format>
#include <fstream>
#include <optional>
#include <sstream>

#include "core/ascii_case.h"
#include "core/path_utf8.h"
#include "core/sha256.h"
#include "game/slash_commands.h"
#include "mq/lua_mq.h" // script_spelled_path

namespace fs = std::filesystem;

namespace hailstone::mq {

namespace {

constexpr std::uintmax_t kMaxMacroFile = 1u << 20;

std::optional<std::string> read_file(const fs::path& p) {
    std::error_code ec;
    if (!fs::is_regular_file(p, ec) || fs::file_size(p, ec) > kMaxMacroFile) return std::nullopt;
    std::ifstream f(p, std::ios::binary);
    if (!f) return std::nullopt;
    std::ostringstream s;
    s << f.rdbuf();
    return s.str();
}

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = ascii_lower(c);
    return out;
}

} // namespace

struct MacroHost::Impl {
    MacroHostEnv env;
    plugin::Hooks::Owner owner = 0;
    std::unique_ptr<Macro> macro;
    std::string name;
    Sha256Digest hash{};
    std::uint32_t caps = 0;
    bool in_pulse = false;
    struct Start {
        std::string name;
        std::vector<std::string> args;
    };
    std::optional<Start> next; // a /macro sent by the running macro: started when its pulse is over
    MacroVars globals;

    void say(const std::string& t) const {
        if (env.print) env.print(t);
    }
    // The file `rel` names inside one of the folders (the exact spelling or the one that differs in case), not out of
    // it through a link.
    std::optional<fs::path> find(const std::string& rel) const {
        const fs::path relative = fs::path(rel).lexically_normal();
        for (const auto& d : env.dirs) {
            std::error_code ec;
            if (!fs::is_directory(d, ec)) continue;
            const auto spelled = script_spelled_path(d, relative);
            if (!spelled || !fs::is_regular_file(*spelled, ec)) continue;
            const fs::path inside = fs::weakly_canonical(*spelled, ec).lexically_relative(fs::weakly_canonical(d, ec));
            if (ec || inside.empty() || *inside.begin() == "..") continue;
            return *spelled;
        }
        return std::nullopt;
    }
    bool start(const std::string& given, const std::vector<std::string>& args, std::string* why);
    void command(std::string_view args);
    std::vector<std::string> list() const;
    void pulse();
    void reap();
    void on_chat(plugin::ChatLine& line);
};

bool MacroHost::Impl::start(const std::string& given, const std::vector<std::string>& args, std::string* why) {
    auto refuse = [&](const std::string& t) {
        if (why) *why = t;
        say("[Macro] " + t);
        return false;
    };
    if (in_pulse) { // the running macro is mid-line: it ends, then this one starts
        if (macro) macro->end();
        next = Start{given, args};
        return true;
    }
    std::string key = lower(given);
    if (key.size() > 4 && key.ends_with(".mac")) key.resize(key.size() - 4);
    // Inside the folder: no "..", nothing rooted or on a drive (script_spelled_path refuses those too).
    if (key.empty() || key.find("..") != std::string::npos) return refuse("no macro named " + given);
    auto file = find(key + ".mac");
    if (!file) return refuse("no macro named " + given);
    auto text = read_file(*file);
    if (!text) return refuse("cannot read " + given + ".mac");
    if (!env.policy) return refuse("macros are off");
    const Sha256Digest digest = sha256(*text);
    std::uint32_t granted = env.policy->caps(plugin::FileKind::Script, digest, key);
    if (granted == 0)
        return refuse(std::format("{} may not run: {}", key, env.policy->refusal(plugin::FileKind::Script)));
    // A macro another script started (mq.cmd("/macro")) gets no more than its starter may do now.
    granted &= plugin::caller_caps();
    if (granted == 0)
        return refuse(std::format("{} may not run: {} may not give it anything it would do", key, plugin::caller_name()));

    MacroEnv me;
    me.registry = env.registry;
    me.context = env.context;
    me.echo = [this](const std::string& t) { say(t); };
    me.run = env.run;
    me.now_ms = env.now_ms;
    me.globals = &globals;
    const std::uint32_t macro_caps = granted;
    me.include = [this, macro_caps, key](std::string_view inc) -> std::optional<std::string> {
        const std::string rel(inc);
        auto path = find(rel);
        if (!path) return std::nullopt;
        auto body = read_file(*path);
        if (!body || !env.policy) return std::nullopt;
        // Its code runs with the macro's capabilities, so its file must be allowed every one of them.
        const std::uint32_t c = env.policy->caps(plugin::FileKind::Script, sha256(*body), key);
        if ((c & macro_caps) != macro_caps) {
            say(std::format("[Macro] #include {} may not run in {}", rel, key));
            return std::nullopt;
        }
        return body;
    };
    std::string err;
    auto loaded = Macro::load(std::move(me), key, *text, args, &err);
    if (!loaded) return refuse(err);
    macro = std::move(loaded);
    name = key;
    hash = digest;
    caps = granted;
    say(std::format("[Macro] running {} ({})", key, plugin::caps_text(caps)));
    return true;
}

void MacroHost::Impl::reap() {
    if (!macro || !macro->ended()) return;
    say("[Macro] " + name + " ended");
    macro.reset();
    caps = 0;
}

void MacroHost::Impl::pulse() {
    if (macro && !in_pulse) {
        in_pulse = true;
        {
            plugin::CallerScope scope(caps, "macro:" + name);
            macro->pulse();
        }
        in_pulse = false;
    }
    reap();
    if (!macro && next) {
        Start s = std::move(*next);
        next.reset();
        start(s.name, s.args, nullptr);
    }
}

void MacroHost::Impl::on_chat(plugin::ChatLine& line) {
    // What a script or plugin wrote (its /echo ...) is not chat the macro waits for; the macro's own lines would feed it.
    if (!macro || line.from_code || !(caps & plugin::kCapEvents) || !macro->wants_chat()) return;
    macro->queue_chat(line.text);
}

std::vector<std::string> MacroHost::Impl::list() const {
    std::vector<std::string> out;
    for (const auto& d : env.dirs) {
        std::error_code ec;
        for (fs::directory_iterator it(d, ec), end; !ec && it != end; it.increment(ec))
            if (it->path().extension() == ".mac") out.push_back(lower(path_utf8(it->path().stem())));
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

void MacroHost::Impl::command(std::string_view args) {
    std::vector<std::string> words;
    std::string_view rest = args;
    while (true) {
        while (!rest.empty() && rest.front() == ' ') rest.remove_prefix(1);
        if (rest.empty()) break;
        words.push_back(game::next_cmd_arg(rest));
    }
    if (words.empty()) {
        if (macro) {
            say("[Macro] running " + name + (macro->paused() ? " (paused)" : ""));
        } else {
            std::string found;
            for (const auto& n : list())
                found += (found.empty() ? "" : ", ") + n;
            say("[Macro] /macro <name> [args] runs scripts/macros/<name>.mac" + (found.empty() ? std::string() : ": " + found));
        }
        return;
    }
    const std::string name_arg = words.front();
    words.erase(words.begin());
    start(name_arg, words, nullptr);
}

MacroHost::MacroHost(MacroHostEnv env) : impl_(std::make_unique<Impl>()) {
    impl_->env = std::move(env);
    Impl* m = impl_.get();
    if (m->env.registry) register_macro_tlos(*m->env.registry);
    m->owner = m->env.hooks->new_owner("macro");
    auto cmd = [m](std::string_view a) { m->command(a); };
    m->env.hooks->add_command(m->owner, "/macro", cmd, plugin::kCapCommands);
    m->env.hooks->add_command(m->owner, "/mac", cmd, plugin::kCapCommands);
    m->env.hooks->add_command(m->owner, "/endmacro", [this](std::string_view) {
        if (!stop()) impl_->say("[Macro] no macro is running");
    }, plugin::kCapCommands);
    m->env.hooks->add_command(m->owner, "/mqpause", [this](std::string_view a) {
        std::optional<bool> want;
        while (!a.empty() && a.front() == ' ') a.remove_prefix(1);
        if (a == "on") want = true;
        else if (a == "off") want = false;
        if (!pause(want)) impl_->say("[Macro] no macro is running");
    }, plugin::kCapCommands);
    m->env.hooks->on_pulse(m->owner, [m] { m->pulse(); });
    m->env.hooks->on_chat(m->owner, [m](plugin::ChatLine& line) {
        m->on_chat(line);
        return plugin::Flow::Continue;
    });
}

MacroHost::~MacroHost() {
    if (impl_->env.hooks) impl_->env.hooks->remove(impl_->owner);
}

bool MacroHost::run(const std::string& name, const std::vector<std::string>& args, std::string* why) {
    return impl_->start(name, args, why);
}

bool MacroHost::stop() {
    Impl& m = *impl_;
    if (!m.macro) return false;
    m.macro->end();
    if (!m.in_pulse) m.reap(); // (a macro that sent /endmacro itself is reaped when its pulse is over)
    m.next.reset();
    return true;
}

bool MacroHost::pause(std::optional<bool> paused) {
    Impl& m = *impl_;
    if (!m.macro) return false;
    m.macro->set_paused(paused.value_or(!m.macro->paused()));
    m.say(std::format("[Macro] {} {}", m.name, m.macro->paused() ? "paused" : "resumed"));
    return true;
}

bool MacroHost::running() const { return impl_->macro != nullptr; }
std::string MacroHost::running_name() const { return impl_->macro ? impl_->name : std::string(); }

std::vector<std::string> MacroHost::list() const { return impl_->list(); }

void MacroHost::policy_changed() {
    Impl& m = *impl_;
    if (!m.macro) return;
    const std::uint32_t now = m.env.policy ? m.env.policy->caps(plugin::FileKind::Script, m.hash, m.name) : 0;
    if (now == 0) {
        m.say(std::format("[Macro] {} stopped: the server's rules no longer allow it", m.name));
        m.macro->end();
        if (!m.in_pulse) {
            m.macro.reset();
            m.caps = 0;
        }
        return;
    }
    m.caps &= now;
}

} // namespace hailstone::mq
