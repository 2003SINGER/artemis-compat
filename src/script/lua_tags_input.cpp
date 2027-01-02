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
    const bool was_waiting = waiting_;
    key_wait_buttons_.clear(); // a plain click wait supersedes an exkey filter
    SetWaiting(true);
    // [autosave allow=2]: core saves once when an input wait is established,
    // after the wait state exists so the checkpoint records waiting=true.
    if (!was_waiting) MaybeAutosaveOnInputWait();
    return true;
}

// [autosave allow=N] — 0 disabled, 1 save on exit/background, 2 save on each
// input wait (core apply_autosave_config). The startup default stays 0 so a
// framework that never sends this tag sees no new files. Core keeps the raw
// allow value; only 2 has a trigger in compat (the hosts own lifecycle and
// do not call back into the engine on pause/exit yet).
bool LuaEngine::TagAutoSave(const std::string &tag, TagAttrs &m) {
    (void)tag;
    int allow = 1; // core's unwrap_or(1) when allow is absent/unparsable
    const auto it = m.find("allow");
    if (it != m.end()) {
        char *end = nullptr;
        const long parsed = std::strtol(it->second.c_str(), &end, 10);
        if (end != it->second.c_str() && *end == '\0') allow = static_cast<int>(parsed);
    }
    autosave_allow_ = allow;
    Log(kLogInfo, "[autosave] allow=" + std::to_string(allow));
    return true;
}

// [exkey] — key wait (core WaitReason::KeyWait). Button codes come from `btn`
// and the numeric attributes 0..9 (core collects both). This is a raw handler
// because numeric Lua table keys are not part of the shared string attr map:
// e:tag{"exkey", [0]="13"} must behave like the runner's 0="13" spelling.
// No usable button code => an ordinary advance/click wait (core's empty list).
bool LuaEngine::TagExkeyRaw(lua_State *L) {
    LuaEngine *self = Self(L);
    if (!self || !lua_istable(L, 2)) return false;
    std::set<int> keys;
    auto add = [&](const char *raw) {
        if (!raw) return;
        std::string s(raw);
        const size_t first = s.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) return;
        const size_t last = s.find_last_not_of(" \t\r\n");
        s = s.substr(first, last - first + 1);
        char *end = nullptr;
        const long code = std::strtol(s.c_str(), &end, 10);
        // Unparsable/out-of-range entries keep core's "never matches" intent
        // without making the wait unreleasable by a valid sibling code.
        if (end != s.c_str() && *end == '\0' && code >= 0 &&
            code < InputState::Count)
            keys.insert(static_cast<int>(code));
    };
    auto read_string = [&](const std::string &name) {
        lua_getfield(L, 2, name.c_str());
        const char *raw = lua_tostring(L, -1);
        add(raw);
        lua_pop(L, 1);
    };
    auto read_number = [&](int index) {
        lua_rawgeti(L, 2, index);
        const char *raw = lua_tostring(L, -1);
        add(raw);
        lua_pop(L, 1);
    };
    read_string("btn");
    for (int i = 0; i < 10; ++i) {
        read_string(std::to_string(i));
        // Array slot 1 is the tag name itself, never a button code.
        if (i != 1) read_number(i);
    }
    const bool was_waiting = self->waiting_;
    self->key_wait_buttons_ = keys;
    self->SetWaiting(true);
    // A non-empty button list is not releasable by an ordinary advance/click;
    // DispatchFrameInput debounces only matching key presses.
    if (!keys.empty()) self->wait_accept_input_ = false;
    if (!was_waiting) self->MaybeAutosaveOnInputWait();
    return true;
}

// setonvideofinish/delonvideofinish — id is a layer id (an absent/empty id
// registers the fullscreen/global handler). Attributes follow core's
// VideoFinishHandler: file/label/call/handler.
bool LuaEngine::TagVideoFinish(const std::string &tag, TagAttrs &m) {
    std::string id;
    const auto id_it = m.find("id");
    if (id_it != m.end() && !id_it->second.empty()) id = id_it->second;
    if (tag.rfind("del", 0) == 0) {
        videofinish_.erase(id);
        return true;
    }
    VideoFinishHandler handler;
    if (const auto it = m.find("file"); it != m.end()) handler.file = it->second;
    if (const auto it = m.find("label"); it != m.end()) handler.label = it->second;
    if (const auto it = m.find("handler"); it != m.end()) handler.handler = it->second;
    if (const auto it = m.find("call"); it != m.end())
        handler.call = std::atoi(it->second.c_str()) != 0;
    handler.attrs = {m.begin(), m.end()};
    videofinish_[id] = std::move(handler);
    Log(kLogInfo, std::string("videofinish handler: id=") +
                      (id.empty() ? std::string("(global)") : id));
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
// soundfinish / videofinish / automodein/out) keep their own paths.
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
