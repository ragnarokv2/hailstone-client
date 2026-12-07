#include "mq/macro.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <format>
#include <set>

#include "core/ascii_case.h"
#include "game/item_links.h"
#include "mq/calc.h"
#include "mq/event_pattern.h"
#include "mq/parse.h"

namespace hailstone::mq {

namespace {

using hailstone::ascii_lower;

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = ascii_lower(c);
    return out;
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

bool is_space(char c) { return c == ' ' || c == '\t'; }

// The first word and the rest, split at a space or tab.
std::string_view take_word(std::string_view& rest) {
    rest = trim(rest);
    std::size_t n = 0;
    while (n < rest.size() && !is_space(rest[n])) ++n;
    const auto word = rest.substr(0, n);
    rest = trim(rest.substr(n));
    return word;
}

// A comment starts at a '|' outside (), [], ${} and quotes: "||" in a condition and Spawn[npc|radius] stay. (MQ's own
// rule for '|' inside a line is not documented; docs/unknowns.md.)
std::string_view strip_comment(std::string_view s) {
    int paren = 0, bracket = 0, brace = 0;
    bool quote = false;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '"') quote = !quote;
        else if (quote) continue;
        else if (c == '(') ++paren;
        else if (c == ')') paren = std::max(0, paren - 1);
        else if (c == '[') ++bracket;
        else if (c == ']') bracket = std::max(0, bracket - 1);
        else if (c == '$' && i + 1 < s.size() && s[i + 1] == '{') { ++brace; ++i; }
        else if (c == '}' && brace > 0) --brace;
        else if (c == '|' && paren == 0 && bracket == 0 && brace == 0) return s.substr(0, i);
    }
    return s;
}

bool starts_ci(std::string_view s, std::string_view p) { return hailstone::istarts_with(s, p); }

// Words separated by spaces; a "quoted run" is one word, its quotes dropped (/call's arguments).
std::vector<std::string> split_args(std::string_view s) {
    std::vector<std::string> out;
    std::size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && is_space(s[i])) ++i;
        if (i >= s.size()) break;
        std::string word;
        if (s[i] == '"') {
            ++i;
            while (i < s.size() && s[i] != '"') word += s[i++];
            if (i < s.size()) ++i;
        } else {
            while (i < s.size() && !is_space(s[i])) word += s[i++];
        }
        out.push_back(std::move(word));
    }
    return out;
}

// The index of the ')' that closes the '(' at `open`; npos when it is not closed.
std::size_t match_paren(std::string_view s, std::size_t open) {
    int depth = 0;
    for (std::size_t i = open; i < s.size(); ++i) {
        if (s[i] == '(') ++depth;
        else if (s[i] == ')' && --depth == 0) return i;
    }
    return std::string_view::npos;
}

// A number with an optional unit as milliseconds: a bare number is tenths of a second (MQ's timers), s, m, h and d are
// seconds, minutes, hours and days; "ms" is milliseconds.
std::optional<std::int64_t> duration_ms(std::string_view text) {
    text = trim(text);
    std::size_t n = 0;
    while (n < text.size() && (std::isdigit(static_cast<unsigned char>(text[n])) || text[n] == '.' ||
                               (n == 0 && (text[n] == '-' || text[n] == '+'))))
        ++n;
    double v = 0;
    if (n == 0 || !parse_float(text.substr(0, n), v)) return std::nullopt;
    const std::string unit = lower(trim(text.substr(n)));
    double scale = 100;
    if (unit == "s") scale = 1000;
    else if (unit == "m") scale = 60000;
    else if (unit == "h") scale = 3600000;
    else if (unit == "d") scale = 86400000;
    else if (unit == "ms") scale = 1;
    else if (!unit.empty()) return std::nullopt;
    const auto ms = whole_number(v * scale);
    return ms;
}

std::string number_text(double d) {
    if (std::floor(d) == d && std::fabs(d) < 1e15) return std::to_string(static_cast<std::int64_t>(d));
    return std::format("{:.2f}", d);
}

bool type_word(std::string_view w, MacroVar::Type& t) {
    const std::string l = lower(w);
    if (l == "string" || l == "array") t = MacroVar::Type::String;
    else if (l == "int" || l == "int64" || l == "byte") t = MacroVar::Type::Int;
    else if (l == "float") t = MacroVar::Type::Float;
    else if (l == "bool") t = MacroVar::Type::Bool;
    else if (l == "timer") t = MacroVar::Type::Timer;
    else return false;
    return true;
}

bool scope_word(std::string_view w, MacroVar::Scope& s) {
    const std::string l = lower(w);
    if (l == "local") s = MacroVar::Scope::Local;
    else if (l == "outer") s = MacroVar::Scope::Outer;
    else if (l == "global") s = MacroVar::Scope::Global;
    else return false;
    return true;
}

struct Line {
    std::string text; // trimmed, comment stripped
    int file = 0, no = 0;
    enum class Kind : std::uint8_t { Command, Sub, Label } kind = Kind::Command;
    bool close = false, open = false, has_else = false;
    int a = -1;    // a closing '}': its opener; /next: its /for
    int b = -1;    // /if and else-/if: the closing '}' it falls to when false; /while: its closing '}'; /for: its /next
    int skip = -1; // a '}' with else: the line after the whole chain
    std::string word; // a command's first word, lower case ("/if"); a Sub's name, lower case
};

struct EventDef {
    std::string name, pattern;
};

struct Frame {
    int sub = -1;
    int ret_pc = 0;
    int argc = 0;
    MacroVars vars;
    struct ForState {
        double end = 0, step = 1;
        std::string var;
    };
    std::map<int, ForState> fors;
    int de_line = -1; // the /doevents line whose events are being called
    struct Pending {
        int sub = -1;
        std::vector<std::string> args;
    };
    std::deque<Pending> pending;
};

} // namespace

struct Macro::Impl {
    MacroEnv env;
    std::string title; // the macro's name
    std::vector<std::string> files;
    std::vector<Line> lines;
    std::vector<EventDef> events;
    std::map<std::string, int> subs; // lower-case name -> Sub line
    int turbo = kDefaultTurbo;

    std::vector<Frame> frames;
    int pc = 0;
    bool jumped = false, ended = false, paused = false;
    std::string ret = "NULL";
    MacroVars own_globals;
    std::deque<std::string> chat;
    bool delaying = false;
    std::int64_t delay_until = 0;
    std::string delay_cond;
    Context ctx;
    const Type* timer_type = nullptr;
    std::vector<std::string> start_args;

    std::int64_t now() const {
        if (env.now_ms) return env.now_ms();
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count();
    }
    MacroVars& globals() { return env.globals ? *env.globals : own_globals; }

    // ---- loading
    std::string where(int i) const {
        const Line& l = lines[static_cast<std::size_t>(i)];
        return std::format("{}@{}", files[static_cast<std::size_t>(l.file)], l.no);
    }
    bool load_text(std::string_view text, int file, int depth, std::set<std::string>& seen, std::string& err);
    bool link(std::string& err);

    // ---- running
    void refresh_context() {
        if (env.context) ctx = env.context();
        ctx.registry = env.registry;
        ctx.macro_var = [this](std::string_view n, std::string_view i) { return variable(n, i); };
    }
    std::string expand(std::string_view s) { return parse_macro_data(ctx, s); }
    bool truthy(std::string_view expanded) {
        const auto v = calculate(expanded);
        return v && *v != 0;
    }
    void fail(const std::string& msg);
    void finish() { ended = true; }
    void step();
    void exec_line(const Line& l);
    void exec_command(std::string_view stmt, int idx);
    void send(std::string line);
    void if_stmt(int idx, std::string_view stmt, bool opens);
    void run_else(int b);
    void finish_single(int idx, std::string_view rest);
    void call_sub(int sub_line, const std::vector<std::string>& args, int ret_pc);
    void do_return(std::string value);
    void do_declare(std::string_view args);
    void do_varset(std::string_view args, bool calc);
    void do_delay(std::string_view args);
    void do_doevents(std::string_view args);
    void do_for(int idx, std::string_view args);
    void do_next(int idx);
    void do_goto(std::string_view args);

    // ---- variables
    MacroVar* find_var(std::string_view name);
    const MacroVar* find_var(std::string_view name) const {
        return const_cast<Impl*>(this)->find_var(name);
    }
    bool assign(MacroVar& v, std::size_t cell, std::string_view text);
    bool assign_number(MacroVar& v, std::size_t cell, double d);
    bool cell_index(const MacroVar& v, std::string_view index, std::size_t& out) const;
    Value read_cell(const MacroVar& v, std::size_t cell) const;
    std::optional<Value> variable(std::string_view name, std::string_view index) const;
    MacroVar& declare(MacroVars& into, std::string name, MacroVar var);
    void set_default(MacroVar& v);
    void bind_params(Frame& f, const std::vector<std::string>& args);
};

// ---------------------------------------------------------------------------------------------------------------
// Loading

bool Macro::Impl::load_text(std::string_view text, int file, int depth, std::set<std::string>& seen, std::string& err) {
    int no = 0;
    std::size_t pos = 0;
    while (pos <= text.size()) {
        std::size_t eol = text.find('\n', pos);
        if (eol == std::string_view::npos) eol = text.size();
        std::string_view raw = text.substr(pos, eol - pos);
        pos = eol + 1;
        ++no;
        const std::string_view t = trim(strip_comment(trim(raw)));
        if (t.empty()) continue;
        auto fail_here = [&](const std::string& msg) {
            err = std::format("{}@{}: {}", files[static_cast<std::size_t>(file)], no, msg);
            return false;
        };
        if (t.front() == '#') {
            std::string_view rest = t.substr(1);
            const std::string word = lower(take_word(rest));
            if (word == "include") {
                std::string inc(trim(rest));
                if (inc.size() >= 2 && (inc.front() == '"' || inc.front() == '<')) inc = inc.substr(1, inc.size() - 2);
                if (inc.empty()) return fail_here("#include needs a file name");
                if (!seen.insert(lower(inc)).second) continue; // once
                if (depth >= kMaxIncludeDepth) return fail_here("#include nests too deep");
                auto body = env.include ? env.include(inc) : std::nullopt;
                if (!body) return fail_here("cannot read #include " + inc);
                files.push_back(inc);
                if (!load_text(*body, static_cast<int>(files.size()) - 1, depth + 1, seen, err)) return false;
            } else if (word == "event") {
                const std::string ev(take_word(rest));
                std::string pattern(trim(rest));
                if (ev.empty() || pattern.empty()) return fail_here("#event needs a name and the text to wait for");
                if (pattern.front() == '"') {
                    const auto q = pattern.rfind('"');
                    pattern = pattern.substr(1, q > 0 ? q - 1 : 0);
                }
                events.push_back({ev, pattern});
            } else if (word == "turbo") {
                int n = 80; // a bare #turbo: MQ's own number is not documented (docs/unknowns.md)
                if (!trim(rest).empty()) n = int_from_text(rest, n);
                turbo = std::clamp(n, 1, kMaxTurbo);
            }
            // #chat, #define, #bind, #warning ...: read, not run
            continue;
        }
        Line l;
        l.text = std::string(t);
        l.file = file;
        l.no = no;
        if (starts_ci(t, "sub ") || starts_ci(t, "sub\t") || lower(t) == "sub") {
            std::string_view rest = t.substr(3);
            rest = trim(rest);
            const auto paren = rest.find('(');
            l.kind = Line::Kind::Sub;
            l.word = lower(trim(rest.substr(0, paren)));
            if (l.word.empty()) return fail_here("Sub needs a name");
        } else if (t.front() == ':' && t.size() > 1 && t.find(' ') == std::string_view::npos) {
            l.kind = Line::Kind::Label;
            l.word = lower(t.substr(1));
        } else {
            std::string_view rest = t;
            std::size_t n = 0;
            while (n < rest.size() && !is_space(rest[n]) && rest[n] != '(') ++n;
            l.word = lower(rest.substr(0, n));
        }
        lines.push_back(std::move(l));
    }
    return true;
}

bool Macro::Impl::link(std::string& err) {
    struct Open {
        int line;
        char kind;
        std::size_t chain;
    };
    std::vector<Open> st;
    std::vector<std::vector<int>> chains;
    auto bad = [&](int i, const std::string& msg) {
        err = std::format("{}: {}", where(i), msg);
        return false;
    };
    auto finish_chain = [&](std::size_t chain, int end) {
        for (int c : chains[chain]) lines[static_cast<std::size_t>(c)].skip = end + 1;
    };
    for (int i = 0; i < static_cast<int>(lines.size()); ++i) {
        Line& l = lines[static_cast<std::size_t>(i)];
        if (l.kind == Line::Kind::Sub) {
            if (!st.empty()) return bad(st.back().line, "the block is not closed before the next Sub");
            if (!subs.emplace(l.word, i).second) return bad(i, "Sub " + l.word + " is defined twice");
            continue;
        }
        if (l.kind == Line::Kind::Label) continue;
        std::string_view t = l.text;
        std::string_view stmt = t;
        if (t.front() == '}') {
            l.close = true;
            stmt = trim(t.substr(1));
            if (starts_ci(stmt, "else") && (stmt.size() == 4 || !std::isalnum(static_cast<unsigned char>(stmt[4])))) {
                l.has_else = true;
                stmt = trim(stmt.substr(4));
            }
        }
        l.open = t.back() == '{' && (t.size() < 2 || t[t.size() - 2] != '$');
        if (l.close) {
            if (st.empty() || st.back().kind == 'f') return bad(i, "unexpected }");
            const Open o = st.back();
            st.pop_back();
            lines[static_cast<std::size_t>(o.line)].b = i;
            l.a = o.line;
            if (o.kind == 'w') {
                if (l.has_else || l.open) return bad(i, "else after /while");
            } else if (l.has_else) {
                chains[o.chain].push_back(i);
                if (l.open) st.push_back({i, 'i', o.chain});
                else finish_chain(o.chain, i);
            } else {
                if (l.open) return bad(i, "unexpected {");
                finish_chain(o.chain, i);
            }
            // the word of `} else /if (c) {` is the /if's
            if (l.has_else) l.word = lower(stmt.substr(0, stmt.find_first_of(" \t(")));
            else l.word.clear();
        } else if (l.open) {
            if (l.word == "/if") {
                chains.emplace_back();
                st.push_back({i, 'i', chains.size() - 1});
            } else if (l.word == "/while") {
                st.push_back({i, 'w', 0});
            } else {
                return bad(i, "unexpected {");
            }
        } else if (l.word == "/for") {
            st.push_back({i, 'f', 0});
        } else if (l.word == "/next") {
            if (st.empty() || st.back().kind != 'f') return bad(i, "/next without /for");
            lines[static_cast<std::size_t>(st.back().line)].b = i;
            l.a = st.back().line;
            st.pop_back();
        }
    }
    if (!st.empty()) return bad(st.back().line, "the block is never closed");
    if (!subs.contains("main")) {
        err = std::format("{}: no Sub Main", files.front());
        return false;
    }
    for (const auto& ev : events)
        if (!subs.contains(lower("Event_" + ev.name))) {
            err = std::format("{}: #event {} needs Sub Event_{}", files.front(), ev.name, ev.name);
            return false;
        }
    return true;
}

std::unique_ptr<Macro> Macro::load(MacroEnv env, std::string name, std::string_view text,
                                   std::vector<std::string> args, std::string* err) {
    auto impl = std::make_unique<Impl>();
    impl->env = std::move(env);
    impl->title = std::move(name);
    impl->files.push_back(impl->title + ".mac");
    std::string e;
    std::set<std::string> seen;
    if (!impl->load_text(text, 0, 0, seen, e) || !impl->link(e)) {
        if (err) *err = e;
        return nullptr;
    }
    if (impl->env.registry) impl->timer_type = impl->env.registry->find_type("timer");
    impl->start_args = std::move(args);
    impl->frames.emplace_back();
    Frame& f = impl->frames.back();
    f.sub = impl->subs["main"];
    impl->pc = f.sub + 1;
    impl->bind_params(f, impl->start_args);
    return std::unique_ptr<Macro>(new Macro(std::move(impl)));
}

Macro::Macro(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Macro::~Macro() = default;

// ---------------------------------------------------------------------------------------------------------------
// Variables

MacroVar* Macro::Impl::find_var(std::string_view name) {
    for (std::size_t i = frames.size(); i-- > 0;) {
        auto it = frames[i].vars.find(name);
        if (it == frames[i].vars.end()) continue;
        if (i + 1 == frames.size() || it->second.scope == MacroVar::Scope::Outer) return &it->second;
    }
    auto g = globals().find(name);
    return g == globals().end() ? nullptr : &g->second;
}

void Macro::Impl::set_default(MacroVar& v) {
    std::size_t n = 1;
    for (int d : v.dims) n *= static_cast<std::size_t>(d);
    Value zero;
    switch (v.type) {
    case MacroVar::Type::String: zero = Value::string("NULL"); break;
    case MacroVar::Type::Int: zero = Value::integer(0); break;
    case MacroVar::Type::Float: zero = Value::number(0); break;
    case MacroVar::Type::Bool: zero = Value::boolean(false); break;
    case MacroVar::Type::Timer: zero = Value::integer(0); zero.f = 0; break;
    }
    v.cells.assign(n, zero);
}

MacroVar& Macro::Impl::declare(MacroVars& into, std::string name, MacroVar var) {
    set_default(var);
    return into.emplace(std::move(name), std::move(var)).first->second;
}

bool Macro::Impl::cell_index(const MacroVar& v, std::string_view index, std::size_t& out) const {
    if (v.dims.empty()) {
        out = 0;
        return index.empty();
    }
    const auto parts = split_index(index);
    if (parts.size() != v.dims.size()) return false;
    std::size_t flat = 0;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        std::int64_t k = 0;
        if (!parse_int(parts[i], k) || k < 1 || k > v.dims[i]) return false;
        flat = flat * static_cast<std::size_t>(v.dims[i]) + static_cast<std::size_t>(k - 1);
    }
    out = flat;
    return true;
}

Value Macro::Impl::read_cell(const MacroVar& v, std::size_t cell) const {
    const Value& c = v.cells[cell];
    if (v.type != MacroVar::Type::Timer) return c;
    const std::int64_t left = std::max<std::int64_t>(0, c.i - now());
    const std::int64_t deci = (left + 99) / 100;
    if (!timer_type) return Value::integer(deci);
    return Value::object(timer_type, deci, c.f);
}

std::optional<Value> Macro::Impl::variable(std::string_view name, std::string_view index) const {
    if (name.starts_with("Macro.")) {
        const auto what = name.substr(6);
        if (what == "Name") return Value::string(title);
        if (what == "Return") return Value::string(ret);
        if (what == "Params") return Value::integer(frames.empty() ? 0 : frames.back().argc);
        return std::nullopt;
    }
    const MacroVar* v = find_var(name);
    if (!v) return std::nullopt;
    std::size_t cell = 0;
    if (!cell_index(*v, index, cell)) return Value::nil();
    return read_cell(*v, cell);
}

bool Macro::Impl::assign_number(MacroVar& v, std::size_t cell, double d) {
    switch (v.type) {
    case MacroVar::Type::String: v.cells[cell] = Value::string(number_text(d)); return true;
    case MacroVar::Type::Int: {
        const auto w = whole_number(d);
        v.cells[cell] = Value::integer(w.value_or(0));
        return true;
    }
    case MacroVar::Type::Float: v.cells[cell] = Value::number(d); return true;
    case MacroVar::Type::Bool: v.cells[cell] = Value::boolean(d != 0); return true;
    case MacroVar::Type::Timer: return assign(v, cell, number_text(d));
    }
    return false;
}

bool Macro::Impl::assign(MacroVar& v, std::size_t cell, std::string_view text) {
    switch (v.type) {
    case MacroVar::Type::String: v.cells[cell] = Value::string(std::string(text)); return true;
    case MacroVar::Type::Int: v.cells[cell] = Value::integer(int64_from_text(text, 0)); return true;
    case MacroVar::Type::Float: v.cells[cell] = Value::number(double_from_text(text, 0)); return true;
    case MacroVar::Type::Bool: {
        const auto c = calculate(trim(text));
        v.cells[cell] = Value::boolean(c && *c != 0);
        return true;
    }
    case MacroVar::Type::Timer: {
        const auto ms = duration_ms(text);
        Value t = Value::integer(now() + ms.value_or(0));
        t.f = static_cast<double>(ms.value_or(0) / 100);
        v.cells[cell] = t;
        return true;
    }
    }
    return false;
}

void Macro::Impl::bind_params(Frame& f, const std::vector<std::string>& args) {
    f.argc = static_cast<int>(args.size());
    for (std::size_t i = 0; i < args.size(); ++i) {
        MacroVar v;
        declare(f.vars, "Param" + std::to_string(i), v);
        assign(f.vars.find("Param" + std::to_string(i))->second, 0, args[i]);
    }
    // Sub Name(string a, int b): each name (and its type) from the Sub line's list.
    const std::string& text = lines[static_cast<std::size_t>(f.sub)].text;
    const auto open = text.find('(');
    if (open == std::string::npos) return;
    const auto close = text.rfind(')');
    std::string_view list = std::string_view(text).substr(open + 1, close == std::string::npos || close < open ? std::string::npos : close - open - 1);
    std::size_t k = 0;
    for (const auto& part : split_index(list)) {
        std::string_view rest = part;
        std::string_view first = take_word(rest);
        MacroVar v;
        std::string_view pname = first;
        if (!rest.empty()) {
            type_word(first, v.type);
            pname = rest;
        }
        if (pname.empty() || pname == "...") continue;
        const std::string id(pname);
        declare(f.vars, id, v);
        assign(f.vars.find(id)->second, 0, k < args.size() ? std::string_view(args[k]) : std::string_view("NULL"));
        ++k;
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Running

void Macro::Impl::fail(const std::string& msg) {
    if (ended) return;
    ended = true;
    if (!env.echo) return;
    env.echo("[Macro] " + msg);
    if (pc >= 0 && pc < static_cast<int>(lines.size())) {
        const Line& l = lines[static_cast<std::size_t>(pc)];
        const std::string sub = frames.empty() ? std::string("?") : lines[static_cast<std::size_t>(frames.back().sub)].word;
        env.echo(std::format("[Macro] {} ({}): {}", where(pc), sub, l.text));
    }
}

void Macro::Impl::send(std::string line) {
    const auto t = trim(line);
    if (t.empty()) return;
    line = std::string(t);
    // The line is expanded; a "${" left is text (a name another player chose), which the client's own expansion must not read.
    if (line.find("${") != std::string::npos && !starts_ci(line, "/noparse")) line = "/noparse " + line;
    if (env.run) env.run(line);
}

void Macro::Impl::do_return(std::string value) {
    ret = value.empty() ? "NULL" : std::move(value);
    const int back = frames.back().ret_pc;
    frames.pop_back();
    if (frames.empty()) {
        finish();
        return;
    }
    pc = back;
    jumped = true;
}

void Macro::Impl::call_sub(int sub_line, const std::vector<std::string>& args, int ret_pc) {
    if (static_cast<int>(frames.size()) >= kMaxMacroCalls) return fail("calls nest too deep");
    Frame f;
    f.sub = sub_line;
    f.ret_pc = ret_pc;
    frames.push_back(std::move(f));
    bind_params(frames.back(), args);
    pc = sub_line + 1;
    jumped = true;
}

void Macro::Impl::do_goto(std::string_view args) {
    std::string label = lower(trim(args));
    if (!label.empty() && label.front() == ':') label.erase(0, 1);
    for (int i = frames.back().sub + 1; i < static_cast<int>(lines.size()); ++i) {
        const Line& l = lines[static_cast<std::size_t>(i)];
        if (l.kind == Line::Kind::Sub) break;
        if (l.kind == Line::Kind::Label && l.word == label) {
            pc = i;
            jumped = true;
            return;
        }
    }
    fail("cannot find the label :" + label);
}

void Macro::Impl::do_declare(std::string_view args) {
    std::string_view rest = trim(args);
    std::string_view name = take_word(rest);
    std::vector<int> dims;
    if (const auto open = name.find('['); open != std::string_view::npos) {
        const auto close = name.rfind(']');
        if (close == std::string_view::npos || close < open) return fail("the array's size needs a ]");
        std::size_t total = 1;
        for (const auto& d : split_index(name.substr(open + 1, close - open - 1))) {
            std::int64_t n = 0;
            if (!parse_int(d, n) || n < 1 || n > static_cast<std::int64_t>(kMaxMacroArray)) return fail("bad array size " + d);
            total *= static_cast<std::size_t>(n);
            if (total > kMaxMacroArray) return fail("the array is too big");
            dims.push_back(static_cast<int>(n));
        }
        name = name.substr(0, open);
    }
    if (name.empty()) return fail("/declare needs a name");
    MacroVar v;
    v.dims = std::move(dims);
    bool array_word = false;
    for (int k = 0; k < 2; ++k) {
        std::string_view probe = rest;
        const std::string_view w = take_word(probe);
        if (w.empty()) break;
        MacroVar::Type t;
        MacroVar::Scope s;
        if (type_word(w, t)) {
            v.type = t;
            array_word = lower(w) == "array";
        } else if (scope_word(w, s)) {
            v.scope = s;
        } else {
            break;
        }
        rest = probe;
    }
    if (array_word && v.dims.empty()) v.dims.push_back(1);
    MacroVars& into = v.scope == MacroVar::Scope::Global ? globals() : frames.back().vars;
    if (into.contains(name)) return; // declared already (MQ's own answer is not documented; docs/unknowns.md)
    const std::string id(name);
    MacroVar& made = declare(into, id, std::move(v));
    if (!rest.empty())
        for (std::size_t c = 0; c < made.cells.size(); ++c) assign(made, c, rest);
}

void Macro::Impl::do_varset(std::string_view args, bool calc) {
    std::string_view rest = trim(args);
    std::string_view target = take_word(rest);
    std::string_view index;
    if (const auto open = target.find('['); open != std::string_view::npos) {
        const auto close = target.rfind(']');
        if (close == std::string_view::npos || close < open) return fail("the index needs a ]");
        index = target.substr(open + 1, close - open - 1);
        target = target.substr(0, open);
    }
    MacroVar* v = find_var(target);
    if (!v) return fail(std::format("the variable {} does not exist", target));
    std::size_t cell = 0;
    if (!cell_index(*v, index, cell)) return fail(std::format("{}[{}] is out of range", target, index));
    if (!calc) {
        assign(*v, cell, rest);
        return;
    }
    const auto n = calculate(rest);
    if (!n) return fail(std::format("Unparsable in Calculation: '{}'", rest));
    assign_number(*v, cell, *n);
}

void Macro::Impl::do_delay(std::string_view args) {
    std::string_view rest = trim(args);
    // The time is the first word (a ${...} may hold spaces inside its brackets); what follows is the condition, which
    // MQ reads again each pulse, so it stays unexpanded here.
    std::size_t n = 0;
    int depth = 0;
    while (n < rest.size() && (depth > 0 || !is_space(rest[n]))) {
        if (rest[n] == '[' || rest[n] == '{' || rest[n] == '(') ++depth;
        else if (rest[n] == ']' || rest[n] == '}' || rest[n] == ')') depth = std::max(0, depth - 1);
        ++n;
    }
    const std::string time = expand(rest.substr(0, n));
    const auto ms = duration_ms(time);
    if (!ms) return fail(std::format("/delay needs a time, not '{}'", time));
    delay_cond = std::string(trim(rest.substr(n)));
    delay_until = now() + *ms;
    delaying = true;
}

void Macro::Impl::do_for(int idx, std::string_view args) {
    if (idx < 0) return fail("/for is not allowed after a one-line /if");
    // /for var start to end [step n]
    const auto w = split_args(args);
    if ((w.size() != 4 && w.size() != 6) || lower(w[2]) != "to")
        return fail("/for needs: /for var start to end [step n]");
    const auto start = calculate(w[1]);
    const auto end = calculate(w[3]);
    double step = 1;
    if (w.size() >= 6) {
        if (lower(w[4]) != "step") return fail("/for needs: /for var start to end [step n]");
        const auto s = calculate(w[5]);
        if (!s) return fail("bad step " + w[5]);
        step = *s;
    }
    if (!start || !end || step == 0) return fail("/for needs numbers and a step that is not 0");
    MacroVar* v = find_var(w[0]);
    if (!v) { // MQ makes the counter itself
        MacroVar nv;
        nv.type = MacroVar::Type::Int;
        v = &declare(frames.back().vars, w[0], nv);
    }
    if (!v->dims.empty()) return fail(w[0] + " is an array");
    assign_number(*v, 0, *start);
    if (step > 0 ? *start > *end : *start < *end) {
        pc = lines[static_cast<std::size_t>(idx)].b + 1;
        jumped = true;
        return;
    }
    frames.back().fors[idx] = {*end, step, w[0]};
}

void Macro::Impl::do_next(int idx) {
    const Line& l = lines[static_cast<std::size_t>(idx)];
    auto it = frames.back().fors.find(l.a);
    if (it == frames.back().fors.end()) return fail("/next without its /for having run");
    MacroVar* v = find_var(it->second.var);
    if (!v) return fail("the /for variable is gone");
    const Value& cell = v->cells[0];
    const double cur = cell.kind == Value::Kind::Float    ? cell.f
                       : cell.kind == Value::Kind::String ? double_from_text(cell.s, 0)
                                                          : static_cast<double>(cell.i);
    const double next = cur + it->second.step;
    assign_number(*v, 0, next);
    if (it->second.step > 0 ? next <= it->second.end : next >= it->second.end) {
        pc = l.a + 1;
        jumped = true;
    } else {
        frames.back().fors.erase(it);
    }
}

void Macro::Impl::do_doevents(std::string_view args) {
    const auto w = split_args(expand(args));
    const std::string which = w.empty() ? std::string() : w.front();
    if (lower(which) == "flush") {
        chat.clear();
        return;
    }
    const int here = pc;
    if (frames.back().de_line != here) {
        std::deque<std::string> keep;
        for (auto& raw : chat) {
            const std::string text = game::strip_links(raw);
            bool took = which.empty();
            for (const auto& ev : events) {
                if (!which.empty() && !iequals(which, ev.name)) continue;
                const auto m = EventPattern(expand(ev.pattern)).match(text);
                if (!m) continue;
                took = true;
                Frame::Pending p;
                p.sub = subs.at(lower("Event_" + ev.name));
                p.args.push_back(text);
                for (const auto& a : *m) p.args.push_back(a);
                frames.back().pending.push_back(std::move(p));
            }
            if (!took) keep.push_back(std::move(raw));
        }
        chat = std::move(keep);
        frames.back().de_line = here;
    }
    if (frames.back().pending.empty()) {
        frames.back().de_line = -1;
        return;
    }
    Frame::Pending p = std::move(frames.back().pending.front());
    frames.back().pending.pop_front();
    call_sub(p.sub, p.args, here); // back to this line: the next event, or the end of them
}

void Macro::Impl::finish_single(int idx, std::string_view rest) {
    jumped = false;
    exec_command(rest, -1);
    if (!jumped && !ended) {
        pc = idx + 1;
        jumped = true;
    }
}

void Macro::Impl::run_else(int b) {
    const Line& l = lines[static_cast<std::size_t>(b)];
    pc = b + 1;
    jumped = true;
    if (!l.has_else) return;
    std::string_view stmt = trim(std::string_view(l.text).substr(1));
    stmt = trim(stmt.substr(4)); // past "else"
    if (stmt.empty() || stmt == "{") return;
    if (starts_ci(stmt, "/if")) return if_stmt(b, stmt, l.open);
    finish_single(b, stmt);
}

void Macro::Impl::if_stmt(int idx, std::string_view stmt, bool opens) {
    const auto open = stmt.find('(');
    const auto close = open == std::string_view::npos ? open : match_paren(stmt, open);
    if (close == std::string_view::npos) return fail("/if needs (condition)");
    const bool yes = truthy(expand(stmt.substr(open + 1, close - open - 1)));
    const std::string_view rest = trim(stmt.substr(close + 1));
    if (yes) {
        if (opens) {
            pc = idx + 1;
            jumped = true;
        } else if (!rest.empty()) {
            finish_single(idx, rest);
        }
        return;
    }
    if (opens) return run_else(lines[static_cast<std::size_t>(idx)].b);
    pc = idx + 1;
    jumped = true;
}

void Macro::Impl::exec_line(const Line& l) {
    const int idx = pc;
    if (l.close) {
        if (l.has_else) { // the then-block ran to its end: past the rest of the chain
            pc = l.skip;
            jumped = true;
        } else if (lines[static_cast<std::size_t>(l.a)].word == "/while") {
            pc = l.a;
            jumped = true;
        }
        return;
    }
    if (l.word == "/if") return if_stmt(idx, l.text, l.open);
    if (l.word == "/while") {
        const auto open = l.text.find('(');
        const auto close = open == std::string::npos ? open : match_paren(l.text, open);
        if (close == std::string::npos) return fail("/while needs (condition)");
        if (!truthy(expand(std::string_view(l.text).substr(open + 1, close - open - 1)))) {
            pc = l.b + 1;
            jumped = true;
        }
        return;
    }
    if (l.word == "/for") return do_for(idx, std::string_view(l.text).substr(4));
    if (l.word == "/next") return do_next(idx);
    exec_command(l.text, idx);
}

void Macro::Impl::exec_command(std::string_view stmt, int idx) {
    std::string_view rest = stmt;
    const std::string word = [&] {
        std::size_t n = 0;
        while (n < rest.size() && !is_space(rest[n])) ++n;
        std::string w = lower(rest.substr(0, n));
        rest = trim(rest.substr(n));
        return w;
    }();
    if (word == "/if" || word == "/while" || word == "/for" || word == "/next")
        return fail(word + " is not allowed after a one-line /if");
    (void)idx;
    if (word == "/noparse") return send("/noparse " + std::string(rest)); // as written: no ${} of ours
    if (word == "/delay") return do_delay(rest);
    if (word == "/endmacro" || word == "/end") return finish();
    if (word == "/beep") return; // (no sound of its own: nothing in the client plays a system beep)
    const std::string e = expand(rest);
    if (word == "/goto") return do_goto(e);
    if (word == "/declare") return do_declare(e);
    if (word == "/varset") return do_varset(e, false);
    if (word == "/varcalc") return do_varset(e, true);
    if (word == "/deletevar") {
        const std::string id(trim(e));
        for (std::size_t i = frames.size(); i-- > 0;)
            if (frames[i].vars.erase(id)) return;
        globals().erase(id);
        return;
    }
    if (word == "/return") return do_return(std::string(trim(e)));
    if (word == "/doevents") return do_doevents(rest);
    if (word == "/call") {
        auto args = split_args(e);
        if (args.empty()) return fail("/call needs a Sub");
        const auto it = subs.find(lower(args.front()));
        if (it == subs.end()) return fail("the Sub " + args.front() + " does not exist");
        args.erase(args.begin());
        return call_sub(it->second, args, pc + 1);
    }
    send(std::string(word) + (e.empty() ? "" : " " + e));
}

void Macro::Impl::step() {
    if (pc < 0 || pc >= static_cast<int>(lines.size()) || lines[static_cast<std::size_t>(pc)].kind == Line::Kind::Sub) {
        // Past the end, or into the next Sub: MQ's implicit /return.
        jumped = false;
        return do_return({});
    }
    const Line& l = lines[static_cast<std::size_t>(pc)];
    if (l.kind == Line::Kind::Label) {
        ++pc;
        return;
    }
    jumped = false;
    exec_line(l);
    if (!jumped && !ended) ++pc;
}

void Macro::pulse() {
    Impl& m = *impl_;
    if (m.ended || m.paused) return;
    m.refresh_context();
    if (m.delaying) {
        bool done = m.now() >= m.delay_until;
        if (!done && !m.delay_cond.empty()) done = m.truthy(m.expand(m.delay_cond));
        if (!done) return;
        m.delaying = false;
    }
    for (int n = 0; n < m.turbo && !m.ended && !m.paused && !m.delaying; ++n) m.step();
}

void Macro::queue_chat(std::string_view line) {
    Impl& m = *impl_;
    if (m.ended || m.events.empty() || line.empty() || line.size() >= kMaxMacroLine) return;
    m.chat.emplace_back(line);
    if (m.chat.size() > kMaxMacroEvents) m.chat.pop_front();
}

void Macro::set_paused(bool paused) { impl_->paused = paused; }
bool Macro::paused() const { return impl_->paused; }
void Macro::end() { impl_->ended = true; }
bool Macro::ended() const { return impl_->ended; }
const std::string& Macro::name() const { return impl_->title; }
std::size_t Macro::events() const { return impl_->events.size(); }

std::optional<Value> Macro::variable(std::string_view name, std::string_view index) const {
    return impl_->variable(name, index);
}

void register_macro_tlos(Registry& r) {
    if (r.has_tlo("Macro")) return;
    Type& timer = r.type("timer");
    timer.to_value = [](const Context&, const Value& self) { return Value::integer(self.i); };
    timer.members["Value"] = [](const Context&, const Value& self, std::string_view) { return Value::integer(self.i); };
    timer.members["OriginalValue"] = [](const Context&, const Value& self, std::string_view) {
        return Value::integer(static_cast<std::int64_t>(self.f));
    };
    Type& macro = r.type("macro");
    macro.to_value = [](const Context& ctx, const Value&) {
        const auto n = ctx.macro_var ? ctx.macro_var("Macro.Name", {}) : std::nullopt;
        return n ? *n : Value::nil();
    };
    for (const char* member : {"Name", "Return", "Params"})
        macro.members[member] = [member](const Context& ctx, const Value&, std::string_view) {
            const auto v = ctx.macro_var ? ctx.macro_var(std::string("Macro.") + member, {}) : std::nullopt;
            return v ? *v : Value::nil();
        };
    const Type* type = &macro;
    r.add_tlo(
        "Macro",
        [type](const Context& ctx, std::string_view) {
            if (!ctx.macro_var || !ctx.macro_var("Macro.Name", {})) return Value::nil();
            return Value::object(type, 0);
        },
        "the running .mac macro: Name, Return, Params");
}

} // namespace hailstone::mq
