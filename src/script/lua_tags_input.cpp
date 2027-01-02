// lua_tags_input.cpp — input, auto-mode and the seton*/delon* event
// registries.
//
// The framework's key-callback machinery lives here: setonpush routes button
// activation / dialog / UI key handling when a key is pressed, keyconfig
// maps key ids to roles, and the generic setonX/delonX registry stores the
// handler kinds without dedicated engine state (backlog / commandskip /
// controlskip / dirchg / hide / windowbutton ...).
#include "script/lua_engine.h"
#include "log/logger.h"
#include <cctype>
#include <cstdlib>
#include <sstream>
#include <string>

namespace artc {

bool LuaEngine::TagAutoMode(const std::string &tag, TagAttrs &m) {
    if (m.count("allow")) {
        auto_allowed_ = m["allow"] != "0";
        if (!auto_allowed_) SetAutoMode(false);
    }
    if (m.count("stopbyclick")) auto_stop_click_ = m["stopbyclick"] != "0";
    if (m.count("stopbystop")) auto_stop_stop_ = m["stopbystop"] != "0";
    if (m.count("syncse")) {
        auto_sync_se_.clear();
        std::istringstream list(m["syncse"]);
        std::string key;
        while (std::getline(list, key, ',')) if (!key.empty()) auto_sync_se_.push_back(key);
        auto_timer_.Reset();
    }
    return true;
}

bool LuaEngine::TagSkip(const std::string &tag, TagAttrs &m) {
    if (m.count("allow")) {
        skip_allowed_ = m["allow"] != "0";
        if (!skip_allowed_) SetCommandSkip(false);
    }
    if (m.count("unread")) skip_unread_ = m["unread"] != "0";
    return true;
}

// [autoskip_disable] — script-level safety switch: cancel an active auto-play
// and command-skip mode. Permission bits (allow=) are left intact so a later
// framework toggle can re-enable them; control skip (Ctrl) is a separate
// input-owned mode and is not cleared here.
bool LuaEngine::TagAutoSkipDisable(const std::string &tag, TagAttrs &m) {
    (void)tag;
    (void)m;
    SetAutoMode(false);
    SetCommandSkip(false);
    return true;
}

bool LuaEngine::TagAlreadyRead(const std::string &tag, TagAttrs &m) {
    if (m.count("mode")) already_read_enabled_ = m["mode"] != "0";
    return true;
}

bool LuaEngine::TagExec(const std::string &tag, TagAttrs &m) {
    (void)tag;
    const auto &cmd = m["command"];
    if (cmd == "automode") {
        // [exec automode] without mode enables (core apply_exec_command).
        SetAutoMode(m.count("mode") ? m["mode"] != "0" : true);
        return true;
    }
    if (cmd == "skip") {
        SetCommandSkip(m.count("mode") ? m["mode"] != "0" : !command_skip_);
        return true;
    }
    if (cmd == "hide") {
        ToggleHideMode();
        return true;
    }
    if (cmd == "backlog") {
        FireNamedEvent("onbacklogin");
        return true;
    }
    return false;
}

bool LuaEngine::TagAutoModeEvent(const std::string &tag, TagAttrs &m) {
    const auto event = tag.substr(3);
    if (tag.compare(0, 3, "set") == 0) auto_events_[event] = {m.begin(), m.end()};
    else auto_events_.erase(event);
    return true;
}

bool LuaEngine::TagKeyConfig(const std::string &tag, TagAttrs &m) {
    (void)tag;
    if (!m.count("role")) return false;
    char* role_tail = nullptr;
    const long role = std::strtol(m["role"].c_str(), &role_tail, 10);
    if (role_tail == m["role"].c_str() || *role_tail != '\0') return false;
    // Core parse_keyconfig: comma or any whitespace separates key ids; an
    // unparsable id is ignored. An explicit empty list disables the role.
    std::set<int> keys;
    const std::string list = m.count("keys") ? m["keys"] : std::string();
    size_t i = 0;
    while (i < list.size()) {
        while (i < list.size() &&
               (list[i] == ',' ||
                std::isspace(static_cast<unsigned char>(list[i]))))
            ++i;
        size_t j = i;
        while (j < list.size() && list[j] != ',' &&
               !std::isspace(static_cast<unsigned char>(list[j])))
            ++j;
        if (j > i) {
            const std::string item = list.substr(i, j - i);
            char* tail = nullptr;
            const long key = std::strtol(item.c_str(), &tail, 10);
            if (tail != item.c_str() && *tail == '\0' && key >= 0 &&
                key < InputState::Count)
                keys.insert(static_cast<int>(key));
        }
        i = j;
    }
    key_roles_[static_cast<int>(role)] = keys;
    return true;
}

// [avoid file=… windowbutton=…] — emergency overlay configuration. The host
// presents the overlay and mutes output; the engine owns the role state.
bool LuaEngine::TagAvoid(const std::string &tag, TagAttrs &m) {
    (void)tag;
    avoid_file_ = m.count("file") ? m["file"] : std::string();
    avoid_windowbutton_ = m.count("windowbutton")
                              ? std::atoi(m["windowbutton"].c_str()) : 0;
    if (avoid_windowbutton_ < 0) avoid_windowbutton_ = 0;
    if (avoid_windowbutton_ > 2) avoid_windowbutton_ = 2;
    if (avoid_active_ && avoid_file_.empty()) SetAvoid(false);
    return true;
}

// "@" / "p" / "clickwait" — pause the native runner until the next tap.
bool LuaEngine::TagClickWait(const std::string &tag, TagAttrs &m) {
    SetWaiting(true);
    return true;
}

// calllua (framework call_lua()): button exec / p4 callbacks arrive as an
// e:tag {"calllua", function="fn", ...} — e.g. the language buttons'
// exec="langsel_click". The framework convention is fn(e, tag_attrs): the
// attrs table (key/name/btn/...) is param 2 — langsel_click reads p.btn.
// (The asb runner's native calllua lines take the function-only path and
// don't pass through here.)
bool LuaEngine::TagCallLua(const std::string &tag, TagAttrs &m) {
    if (!compositor_) return false;
    if (!m.count("function") || m["function"].empty()) return false;
    if (m["function"] == "fn.pop")
        DoString("local fs=flg and flg.funcstack\n"
             "local c=fn and fn.name and fs and fs[fn.name]\n"
             "e:debug('POP stack='..tostring(fn and fn.name)"
             "..' n='..tostring(c and #c)"
             "..' param='..tostring(fn and fn.param))", "pop");
    std::vector<std::pair<std::string, std::string>> params(m.begin(), m.end());
    CallEvent(m["function"], params, false);
    return true;
}

// KrKr2-Next: setonsoundfinish {id, function} — fired once the voice ends.
bool LuaEngine::TagSoundFinish(const std::string &tag, TagAttrs &m) {
    if (!compositor_) return false;
    const std::string sid = m["id"];
    if (!sid.empty()) {
        if (tag == "setonsoundfinish" && !m["function"].empty())
            onsoundfinish_[sid] = m["function"];
        else
            onsoundfinish_.erase(sid);
    }
    return true;
}

// Framework key-callback registry: setonpush{key=N, function, adv, ui,
// btn} — when key N is pressed the engine calls setonpush_calllua,
// which routes button activation / dialog / UI key handling. Without
// this, tap-driven UI (dialog yes/no, key nav) stays dead.
bool LuaEngine::TagSetOnPush(const std::string &tag, TagAttrs &m) {
    if (!compositor_) return false;
    const auto &ks = m.find("key");
    const int key = ks == m.end() ? 0 : std::atoi(ks->second.c_str());
    if (key > 0) {
        if (tag == "setonpush") {
            onpush_[key] = {m.begin(), m.end()};
        } else {
            onpush_.erase(key);
        }
    }
    return true;
}

// Generic setonX/delonX registry (handler kinds without dedicated state).
// Runs after the exact-name table so dedicated handlers (push /
// soundfinish / automodein/out) keep their own paths; videofinish is
// intentionally unhandled (no engine hook for it yet).
bool LuaEngine::TagGenericSetOn(const std::string &tag, TagAttrs &m) {
    if (!compositor_) return false;
    if (!(tag.rfind("seton", 0) == 0 || tag.rfind("delon", 0) == 0)) return false;
    const std::string key = tag.substr(3); // drop the set/del prefix
    if (key != "push" && key != "soundfinish" && key != "videofinish" &&
        key != "automodein" && key != "automodeout") {
        if (tag.compare(0, 3, "set") == 0)
            named_events_[key] = {m.begin(), m.end()};
        else
            named_events_.erase(key);
    }
    return true;
}

} // namespace artc
