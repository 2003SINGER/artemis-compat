// lua_tag_dispatch.cpp — e:tag{...} entry point and name→handler tables.
//
// l_tag is a thin two-stage dispatcher:
//   1. raw handlers read attrs straight off the Lua table and mostly early-
//      return (TagFontHeightRaw deliberately falls through so the common
//      path still runs — the `font` tag records its height first, then the
//      full handler sees the attr map);
//   2. after the shared attr map `m` is built (values ResolveValue'd, see
//      TraceAndCollectAttrs), an exact-name table routes to the domain
//      handler, and the generic seton*/delon* prefix registry catches the
//      handler kinds without dedicated state.
// Handler return values mirror the original if-chain fall-through: false =
// a gate (compositor_ / sounds_ / …) was not met, so nothing happened and
// the tag ends as a no-op — exactly what the old chain did by skipping the
// block.
#include "script/lua_engine.h"
#include "log/logger.h"
#include <map>
#include <string>

namespace artc {

// Common path: debug log, first-occurrence tag trace, and the attr map.
// Only string keys are tag attributes (array key 1 = tag name); lua_tostring
// would convert a NUMBER key in place and corrupt lua_next iteration
// ("invalid key to 'next'"), so guard by type. Used by the wait gate and the
// compositor.
LuaEngine::TagAttrs LuaEngine::TraceAndCollectAttrs(lua_State *L,
                                                     const std::string &tagname) {
    Log(kLogDebug, "tag: " + tagname);
    // first-occurrence tag trace: reveals what the scripts ask the engine
    // for without flooding logcat at frame rate
    {
        std::string summary = tagname;
        lua_pushnil(L);
        bool first = true;
        while (lua_next(L, 2) != 0) {
            if (lua_type(L, -2) == LUA_TSTRING) {
                const char *k = lua_tostring(L, -2);
                const char *v = lua_tostring(L, -1);
                if (k && v) {
                    summary += first ? " {" : ", ";
                    first = false;
                    summary += std::string(k) + "=" + v;
                }
            }
            lua_pop(L, 1);
        }
        if (!first) summary += "}";
        if (seen_tags_.insert(summary).second) Log(kLogInfo, "tag[trace]: " + summary);
    }
    TagAttrs m;
    lua_pushnil(L);
    while (lua_next(L, 2) != 0) {
        if (lua_type(L, -2) == LUA_TSTRING) {
            const char *k = lua_tostring(L, -2);
            const char *v = lua_tostring(L, -1); // numbers: value slot, safe
            if (k && v) m[k] = ResolveValue(v);
        }
        lua_pop(L, 1);
    }
    return m;
}

const std::unordered_map<std::string, LuaEngine::TagRawHandler> &
LuaEngine::RawTagTable() {
    static const std::unordered_map<std::string, LuaEngine::TagRawHandler> k = {
        {"var", &LuaEngine::TagVarRaw},
        // Records the message-layer height, then falls through (return false)
        // so the full TagFont handler still sees the attr map.
        {"font", &LuaEngine::TagFontHeightRaw},
        {"prohibit", &LuaEngine::TagProhibitRaw},
        {"wordparts", &LuaEngine::TagWordpartsRaw},
        {"indent", &LuaEngine::TagIndentRaw},
        {"lyrename", &LuaEngine::TagLyrenameRaw},
        {"allsoundstop", &LuaEngine::TagAllSoundStopRaw},
        {"debug", &LuaEngine::TagDebugRaw},
        // [exkey] reads 0..9 attrs straight from the table: numeric Lua keys
        // are dropped by the shared string-only attr map.
        {"exkey", &LuaEngine::TagExkeyRaw},
    };
    return k;
}

const std::unordered_map<std::string, LuaEngine::TagHandler> &
LuaEngine::TagTable() {
    static const std::unordered_map<std::string, LuaEngine::TagHandler> k = {
        // input / auto-mode / skip
        {"automode", &LuaEngine::TagAutoMode},
        {"skip", &LuaEngine::TagSkip},
        {"alreadyread", &LuaEngine::TagAlreadyRead},
        {"exec", &LuaEngine::TagExec},
        {"setonautomodein", &LuaEngine::TagAutoModeEvent},
        {"setonautomodeout", &LuaEngine::TagAutoModeEvent},
        {"delonautomodein", &LuaEngine::TagAutoModeEvent},
        {"delonautomodeout", &LuaEngine::TagAutoModeEvent},
        {"keyconfig", &LuaEngine::TagKeyConfig},
        // Click-wait gate ("@" is the pre-@ spelling). "rp" is deliberately
        // NOT here: the official tag docs define it as a scenario page split
        // (message layer) and the framework dispatches it through e:tag
        // during normal page display — treating it as a wait deadlocks the
        // runner at every paragraph.
        {"@", &LuaEngine::TagClickWait},
        {"p", &LuaEngine::TagClickWait},
        {"clickwait", &LuaEngine::TagClickWait},
        {"autosave", &LuaEngine::TagAutoSave},
        {"calllua", &LuaEngine::TagCallLua},
        {"setonpush", &LuaEngine::TagSetOnPush},
        {"delonpush", &LuaEngine::TagSetOnPush},
        {"setonsoundfinish", &LuaEngine::TagSoundFinish},
        {"delonsoundfinish", &LuaEngine::TagSoundFinish},
        {"setonvideofinish", &LuaEngine::TagVideoFinish},
        {"delonvideofinish", &LuaEngine::TagVideoFinish},
        // navigation / wait / system save
        {"video", &LuaEngine::TagVideo},
        {"wait", &LuaEngine::TagWait},
        {"stop", &LuaEngine::TagStopReturn},
        {"return", &LuaEngine::TagStopReturn},
        {"jump", &LuaEngine::TagJump},
        {"call", &LuaEngine::TagCall},
        {"reset", &LuaEngine::TagReset},
        {"exit", &LuaEngine::TagExit},
        {"save", &LuaEngine::TagSave},
        {"syssave", &LuaEngine::TagSysSave},
        {"load", &LuaEngine::TagLoad},
        {"takess", &LuaEngine::TagTakeSs},
        {"savess", &LuaEngine::TagSaveSs},
        {"wt", &LuaEngine::TagWt},
        // [wt0] is core's Generic0: an ordinary click wait (role-0 advance
        // keys/click), not the tween wait [wt] performs in compat.
        {"wt0", &LuaEngine::TagClickWait},
        {"gotitle", &LuaEngine::TagGoTitle},
        // audio: one handler computes the shared channel/time/gain params
        {"splay", &LuaEngine::TagAudio},        {"sxfade", &LuaEngine::TagAudio},
        {"sstop", &LuaEngine::TagAudio},         {"sfade", &LuaEngine::TagAudio},
        {"span", &LuaEngine::TagAudio},          {"seplay", &LuaEngine::TagAudio},
        {"voplay", &LuaEngine::TagAudio},        {"vbplay", &LuaEngine::TagAudio},
        {"bplay", &LuaEngine::TagAudio},         {"s2play", &LuaEngine::TagAudio},
        {"sestop", &LuaEngine::TagAudio},        {"sefade", &LuaEngine::TagAudio},
        {"sepan", &LuaEngine::TagAudio},         {"vstop", &LuaEngine::TagAudio},
        {"vfade", &LuaEngine::TagAudio},         {"vpan", &LuaEngine::TagAudio},
        {"sfadein", &LuaEngine::TagAudio},       {"sfadeout", &LuaEngine::TagAudio},
        {"sefadein", &LuaEngine::TagAudio},      {"sefadeout", &LuaEngine::TagAudio},
        {"voice", &LuaEngine::TagAudio},         {"/voice", &LuaEngine::TagAudio},
        // layers / transitions
        {"lyshader", &LuaEngine::TagLyShader},
        {"lyevent", &LuaEngine::TagLyEvent},
        {"lyc", &LuaEngine::TagLyCreate},
        {"lyprop", &LuaEngine::TagLyProp},
        {"tweenset", &LuaEngine::TagTweenSet},
        {"/tweenset", &LuaEngine::TagTweenSetEnd},
        {"lytween", &LuaEngine::TagLyTween},
        {"lytweendel", &LuaEngine::TagLyTweenDel},
        {"lydel", &LuaEngine::TagLyDel},
        {"flip", &LuaEngine::TagFlip},
        {"trans", &LuaEngine::TagTrans},
        {"lyedit", &LuaEngine::TagLyEdit},
        {"anime", &LuaEngine::TagAnime},
        {"uitrans", &LuaEngine::TagUiTrans},
        {"lydrag", &LuaEngine::TagLyDrag},
        {"hide", &LuaEngine::TagHide},
        {"avoid", &LuaEngine::TagAvoid},
        // Recognized engine-informational / config tags: the framework owns
        // their UI, so store nothing and let the script continue instead of
        // dispatching them as unknown.
        {"scein", &LuaEngine::TagNoOp},          {"sceout", &LuaEngine::TagNoOp},
        {"backlog", &LuaEngine::TagBacklog},
        {"writebacklog", &LuaEngine::TagWriteBacklog},
        {"rclick", &LuaEngine::TagNoOp},
        {"sysshow", &LuaEngine::TagNoOp},         {"syshide", &LuaEngine::TagNoOp},
        {"loadmask", &LuaEngine::TagNoOp},        {"alldelete", &LuaEngine::TagNoOp},
        {"autoskip_disable", &LuaEngine::TagAutoSkipDisable},
        {"repeatedly", &LuaEngine::TagNoOp},
        {"macroadd", &LuaEngine::TagNoOp},        {"macrodel", &LuaEngine::TagNoOp},
        {"loading", &LuaEngine::TagNoOp},         {"saving", &LuaEngine::TagNoOp},
        // Platform/legacy UI no-ops: logged once so they are auditable.
        {"slider", &LuaEngine::TagPlatformNoOp},
        {"statusbar", &LuaEngine::TagPlatformNoOp},
        // Host-UI / filesystem / debug helpers.
        {"caption", &LuaEngine::TagCaption},
        {"mouse", &LuaEngine::TagMouse},
        {"file", &LuaEngine::TagFile},
        {"debugprint", &LuaEngine::TagDebugPrint},
        // message-layer text pipeline
        {"fontdefault", &LuaEngine::TagFontDefault},
        {"fontinit", &LuaEngine::TagFontInit},
        {"font_close", &LuaEngine::TagFontClose},
        {"glyph", &LuaEngine::TagGlyph},
        {"chgmsg", &LuaEngine::TagChgMsg},
        {"scetween", &LuaEngine::TagScetween},
        {"/chgmsg", &LuaEngine::TagChgMsgEnd},
        {"rp", &LuaEngine::TagRp},
        {"ruby", &LuaEngine::TagRuby},
        {"/ruby", &LuaEngine::TagRubyEnd},
        {"print", &LuaEngine::TagPrint},
        {"rt", &LuaEngine::TagRt},
        {"link", &LuaEngine::TagLink},
        {"/link", &LuaEngine::TagLinkEnd},
        {"linkdisable", &LuaEngine::TagLinkDisable},
        {"linkenable", &LuaEngine::TagLinkEnable},
        {"dialog", &LuaEngine::TagDialog},
        // Note: "font" is here too — the raw stage only records the height
        // and falls through, the common path then runs the full handler.
        {"font", &LuaEngine::TagFont},
        // Real scripts spell the closing tag "/font"; compat already had the
        // handler under the font_close name, so this is a pure alias.
        {"/font", &LuaEngine::TagFontClose},
    };
    return k;
}

// True when the framework tag-filter table (e:setTagFilter(tags)) registers a
// function for `tag` — core resolves nested names like tags.msgon by walking
// dotted table keys. Such tags are framework handlers, not unknown natives.
bool LuaEngine::TagFilterHandles(const std::string &tag) {
    if (tag.empty() || tag_filter_ref_ < 0 || !L_) return false;
    lua_rawgeti(L_, LUA_REGISTRYINDEX, tag_filter_ref_);
    bool handled = false;
    if (lua_istable(L_, -1)) {
        handled = true;
        size_t start = 0;
        for (;;) {
            const size_t dot = tag.find('.', start);
            const std::string part =
                tag.substr(start, dot == std::string::npos ? std::string::npos : dot - start);
            lua_getfield(L_, -1, part.c_str());
            lua_remove(L_, -2);
            if (dot == std::string::npos) {
                handled = lua_isfunction(L_, -1);
                break;
            }
            if (!lua_istable(L_, -1)) {
                handled = false;
                break;
            }
            start = dot + 1;
        }
    }
    lua_pop(L_, 1);
    return handled;
}

// One WARN per genuinely unclaimed native tag name. Startup/regression noise
// stays bounded because every occurrence after the first is silent.
void LuaEngine::ReportUnknownTag(const std::string &tag) {
    if (tag.empty()) return;
    if (unknown_tags_.insert(tag).second)
        Log(kLogWarn, "unknown native tag: " + tag);
}

// e:tag{ "tagname", key=value, ... } — native tag dispatcher.
int LuaEngine::l_tag(lua_State *L) {
    LuaEngine *self = Self(L);
    if (!self || !lua_istable(L, 2)) return 0;
    // Runner-dispatched tags carry a marker so malformed bridge calls cannot
    // suppress the next Lua tag's audit; both origins share the same
    // one-WARN-per-name unknown-tag report.
    self->dispatch_tag_pending_ = false;

    // element 1 of the array part is the tag name
    lua_rawgeti(L, 2, 1);
    const char *tag = lua_tostring(L, -1);
    std::string tagname = tag ? tag : "";
    lua_pop(L, 1);

    // Stage 1: raw-table handlers (attrs read straight off the Lua table).
    const auto raw = RawTagTable().find(tagname);
    const bool raw_known = raw != RawTagTable().end();
    if (raw_known && (self->*(raw->second))(L)) return 0;

    // Stage 2: common path (trace + attr map), exact-name table, then the
    // generic seton*/delon* prefix registry for kinds without dedicated state.
    TagAttrs m = self->TraceAndCollectAttrs(L, tagname);
    const auto it = TagTable().find(tagname);
    const bool exact_known = it != TagTable().end();
    if (exact_known && (self->*(it->second))(tagname, m)) return 0;
    const bool seton_family = tagname.rfind("seton", 0) == 0 ||
                              tagname.rfind("delon", 0) == 0;
    self->TagGenericSetOn(tagname, m);

    // Stage 3: original-engine semantics — a tag matched by neither the
    // framework filter (tags.*) nor the native table is invoked as a Lua
    // global of the same name, fn(e, attrs). The framework relies on this
    // for handlers it defines as plain globals (e.g. yesno, whose tags.yesno
    // registration is commented out because the fallback makes it
    // redundant). Only engages when the global is a function.
    lua_getglobal(L, tagname.c_str());
    if (lua_isfunction(L, -1)) {
        lua_pop(L, 1);
        const std::vector<std::pair<std::string, std::string>> attrs(m.begin(), m.end());
        self->CallEvent(tagname, attrs, false);
        return 0;
    }
    lua_pop(L, 1);
    // Audit only tags that are neither a native handler (raw/exact/table
    // filter), part of the seton*/delon* family, nor a framework Lua global.
    // A native handler that declined for lack of a gate is still known.
    if (!raw_known && !exact_known && !seton_family &&
        !self->TagFilterHandles(tagname))
        self->ReportUnknownTag(tagname);
    return 0;
}

} // namespace artc
