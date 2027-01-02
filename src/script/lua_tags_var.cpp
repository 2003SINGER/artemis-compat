// lua_tags_var.cpp — `var` and `debug` tag handlers.
//
// The `var` tag is the engine's variable system: direct assignment
// (name+data), the system= helper family (random / substr / explode /
// base64 / date / layer info / …) and the sysvals passthrough. `debug`
// mirrors the ini DEBUG_MODE / DEBUG_LEVEL globals.
#include "script/lua_engine.h"
#include "render/compositor.h"
#include "audio/audio_channels.h"
#include "log/logger.h"
#include "util/save_storage.h"
#include <cmath>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <cstdlib>
#include <ctime>
#include <string>

namespace artc {

// {"var", name="t.os", system="os"} → store the engine system value
bool LuaEngine::TagVarRaw(lua_State *L) {
    lua_getfield(L, 2, "name");
    const char *name = lua_tostring(L, -1);
    // {"var", name=…, data=pluto串} — fsave_pluto bank. The [save] tag
    // persists these; on reboot LoadSystemData re-injects them so the
    // framework's fload_pluto→e:var can restore sys/conf/gscr.
    lua_getfield(L, 2, "data");
    size_t data_size=0;
    const char *data = lua_tolstring(L, -1, &data_size);
    if (name && data) {
        vars_[name] = ResolveValue(std::string(data,data_size));
        lua_pop(L, 2);
        return true;
    }
    lua_pop(L, 1);   // nil data
    lua_getfield(L, 2, "system");
    const char *sys = lua_tostring(L, -1);
    if (name && sys) {
        auto field = [&](const char *k) -> std::string {
            lua_getfield(L, 2, k);
            const char *s = lua_tostring(L, -1);
            std::string r = s ? s : "";
            lua_pop(L, 1);
            return r;
        };
        auto rfield = [&](const char *k) -> std::string {
            return ResolveValue(field(k));
        };
        const std::string S(sys);
        if (S == "delete") {
            if (std::string(name).empty()) vars_.clear();
            else vars_.erase(name);
        } else if (S == "var_exist") {
            const std::string target = field("target");
            const bool exists = vars_.count(target) || sysvals_.count(target);
            vars_[name] = exists ? "1" : "0";
        } else if (S == "random") {
            const long long mn = rfield("min").empty() ? 0 : std::strtoll(rfield("min").c_str(), nullptr, 0);
            const std::string max_s = rfield("max");
            const long long mx = max_s.empty() ? INT64_MAX : std::strtoll(max_s.c_str(), nullptr, 0);
            long long v = mn;
            if (mx > mn) v = mn + (static_cast<long long>(rand()) % (mx - mn + 1));
            vars_[name] = std::to_string(v);
        } else if (S == "length") {
            const std::string src = rfield("source");
            vars_[name] = std::to_string(field("mode") == "1"
                                                   ? Utf8Length(src)
                                                   : static_cast<int>(src.size()));
        } else if (S == "find") {
            const std::string src = rfield("source");
            const std::string needle = rfield("string");
            const size_t pos = src.find(needle);
            vars_[name] = std::to_string(pos == std::string::npos ? -1
                                                                   : static_cast<long long>(pos));
        } else if (S == "substr") {
            const std::string src = rfield("source");
            const long long pos = std::strtoll(rfield("position").c_str(), nullptr, 0);
            const std::string len_s = rfield("length");
            const long long len = len_s.empty() ? static_cast<long long>(src.size())
                                                : std::strtoll(len_s.c_str(), nullptr, 0);
            if (field("mode") == "1") {
                vars_[name] = Utf8Substr(src, pos < 0 ? 0 : static_cast<size_t>(pos),
                                               len < 0 ? 0 : static_cast<size_t>(len));
            } else {
                const size_t start = pos < 0 ? 0 : std::min<size_t>(pos, src.size());
                const size_t end = std::min<size_t>(start + (len < 0 ? 0 : len), src.size());
                vars_[name] = src.substr(start, end - start);
            }
        } else if (S == "explode") {
            const auto parts = SplitEscaped(rfield("source"), field("delimiter"), field("escape"));
            for (size_t i = 0; i < parts.size(); ++i)
                vars_[std::string(name) + "." + std::to_string(i)] = parts[i];
            vars_[std::string(name) + ".size"] = std::to_string(parts.size());
        } else if (S == "unixtime") {
            vars_[name] = std::to_string(static_cast<long long>(std::time(nullptr)));
        } else if (S == "base64_encode") {
            vars_[name] = Base64Encode(rfield("source"));
        } else if (S == "url_encode") {
            vars_[name] = UrlEncode(rfield("source"));
        } else if (S == "url_decode") {
            vars_[name] = UrlDecode(rfield("source"));
        } else if (S == "fullscreen" || S == "minimize") {
            vars_[name] = "0";
        } else if (S == "screen_width") {
            vars_[name] = sysvals_.count("screen_width")
                                ? sysvals_["screen_width"] : "1280";
        } else if (S == "screen_height") {
            vars_[name] = sysvals_.count("screen_height")
                                ? sysvals_["screen_height"] : "720";
        } else if (S == "file_exist" || S == "file_exists") {
            const std::string file = rfield("file");
            bool exists = false;
            if (file.size() >= 4) {
                std::string low = file;
                for (char &c : low) c = static_cast<char>(std::tolower((unsigned char)c));
                exists = low.compare(low.size() - 4, 4, ".exe") == 0;
            }
            if (!exists && packs_) exists = packs_->Exists(file);
            const std::string save = field("save");
            if (!exists && !save.empty() && save != "0") {
                const auto path = SavePath(save_dir_, file);
                std::error_code error;
                exists = !path.empty() && std::filesystem::is_regular_file(path, error);
            }
            vars_[name] = exists ? "1" : "0";
        } else if (S == "date") {
            // Save metadata reads six dotted calendar fields, not a Unix
            // timestamp or the literal string "date". Use local wall time
            // independently of the pausable monotonic animation clock.
            const std::time_t now=std::time(nullptr);std::tm date{};
#if defined(_WIN32)
            const bool valid=localtime_s(&date,&now)==0;
#else
            const bool valid=localtime_r(&now,&date)!=nullptr;
#endif
            if(valid) {
                const std::string prefix=std::string(name)+".";
                for(const auto& field:std::vector<std::pair<std::string,int>>{
                    {"year",date.tm_year+1900},{"month",date.tm_mon+1},{"day",date.tm_mday},
                    {"hour",date.tm_hour},{"minute",date.tm_min},{"second",date.tm_sec}})
                    vars_[prefix+field.first]=std::to_string(field.second);
            } else Log(kLogError,"date: local wall clock conversion failed");
        } else if (S == "get_backlog_size") {
            vars_[name] = std::to_string(backlog_pages_.size());
        } else if (S == "get_backlog_tags") {
            const long long requested = std::strtoll(rfield("page").c_str(), nullptr, 0);
            const bool allfont = field("allfont") == "1" ||
                                 field("allfont") == "true" ||
                                 field("allfont") == "on";
            std::vector<std::string> tags;
            if (requested >= 0 &&
                static_cast<size_t>(requested) < backlog_pages_.size()) {
                const auto &page = backlog_pages_[static_cast<size_t>(requested)];
                tags = page.tags;
                if (allfont && !page.font.empty())
                    tags.insert(tags.begin(), page.font);
            }
            SetPseudoArray(name, tags);
        } else if (S == "get_message_tags") {
            std::string id = field("id");
            if (id.empty()) id = msg_layer_;
            const bool allfont = field("allfont") == "1" ||
                                 field("allfont") == "true" ||
                                 field("allfont") == "on";
            std::vector<std::string> tags;
            auto page = page_tags_.find(id);
            if (page != page_tags_.end()) tags = page->second;
            if (allfont) {
                auto fit = font_of_.find(id);
                if (fit != font_of_.end()) {
                    const std::string font = FontTagToken(fit->second);
                    if (!font.empty()) tags.insert(tags.begin(), font);
                }
            }
            SetPseudoArray(name, tags);
        } else if (S == "get_sound_info") {
            // Core var/get_sound_info.md shape. The snapshot is the channels'
            // current target values (not mid-fade interpolation); gain is the
            // effective target after e:set*Volume scaling, pan is -1000..1000.
            const std::string nm(name);
            if (!sounds_) {
                // No audio host: core's conservative fallback ("nothing is
                // playing") is a bare 0 at the requested name.
                vars_[nm] = "0";
            } else {
                const std::string id = rfield("id");
                if (!id.empty()) {
                    AudioChannels::ChannelSnapshot snap;
                    // BGM is not part of the non-BGM channel query space.
                    if (id != "bgm" && sounds_->SnapshotChannel(id, snap)) {
                        vars_[nm + ".playing"] = "1";
                        vars_[nm + ".gain"] = std::to_string(snap.gain);
                        vars_[nm + ".pan"] = std::to_string(snap.pan);
                    } else {
                        // Documented absent-id shape: only name.playing=0.
                        vars_[nm + ".playing"] = "0";
                    }
                } else {
                    AudioChannels::ChannelSnapshot bgm;
                    if (sounds_->SnapshotChannel("bgm", bgm)) {
                        vars_[nm + ".playing"] = "1";
                        vars_[nm + ".gain"] = std::to_string(bgm.gain);
                        vars_[nm + ".pan"] = std::to_string(bgm.pan);
                    } else {
                        // BGM stopped/missing: playing=0, gain=1000, pan=0.
                        vars_[nm + ".playing"] = "0";
                        vars_[nm + ".gain"] = "1000";
                        vars_[nm + ".pan"] = "0";
                    }
                    int index = 0;
                    for (const auto &ch : sounds_->ActiveChannels()) {
                        if (ch.channel == "bgm") continue;
                        const std::string prefix =
                            nm + "." + std::to_string(index);
                        vars_[prefix + ".id"] = ch.channel;
                        vars_[prefix + ".playing"] = "1";
                        vars_[prefix + ".gain"] = std::to_string(ch.gain);
                        vars_[prefix + ".pan"] = std::to_string(ch.pan);
                        ++index;
                    }
                    vars_[nm + ".size"] = std::to_string(index);
                }
            }
        } else if (S == "get_message_layer_width" ||
                   S == "get_message_layer_height" ||
                   S == "get_message_layer_line_width") {
            // Core's message-layer metrics: overall width / height / last line
            // width of the current message layer's real text layout. The GL
            // compositor owns the layout; headless hosts have no rasterizer
            // and report invalid, so the height keeps the legacy font-tag
            // approximation while width/line width stay unset (0).
            TextMetrics metrics;
            const bool measured =
                compositor_ && !msg_layer_.empty() &&
                compositor_->TextMetricsForLayer(msg_layer_, &metrics) &&
                metrics.valid;
            if (S == "get_message_layer_width") {
                vars_[name] = measured
                                  ? std::to_string(static_cast<int>(
                                        std::lround(metrics.width)))
                                  : "0";
            } else if (S == "get_message_layer_height") {
                vars_[name] = measured
                                  ? std::to_string(static_cast<int>(
                                        std::lround(metrics.height)))
                                  : std::to_string(msg_layer_height_);
            } else {
                vars_[name] = measured
                                  ? std::to_string(static_cast<int>(
                                        std::lround(metrics.line_width)))
                                  : "0";
            }
        } else if (std::string(sys) == "get_layer_info") {
            // slider_dragX reads the pinned layer's stored left to derive
            // the drag percentage — return the raw stored offsets.
            lua_getfield(L, 2, "id");
            const char *lid = lua_tostring(L, -1);
            lua_pop(L, 1);
            if (lid && compositor_) {
                const auto info = compositor_->GetLayerInfo(lid);
                const std::string nm(name);
                if (info.found) {
                    // The framework reads <name>.left/.top/.width/.height
                    // (e.g. getTabletPos: e:var("t.ly.left")). Store the
                    // bare name too for older callers.
                    vars_[nm] = std::to_string((int)info.left);
                    vars_[nm + ".left"] = std::to_string((int)info.left);
                    vars_[nm + ".top"] = std::to_string((int)info.top);
                    vars_[nm + ".width"] = std::to_string((int)info.width);
                    vars_[nm + ".height"] = std::to_string((int)info.height);
                    if (std::string(lid).find("zmask") != std::string::npos ||
                        std::string(lid).find(".mw.tb") != std::string::npos)
                        Log(kLogInfo, std::string("layer_info: ") + lid + " left=" +
                                          std::to_string((int)info.left) + " width=" +
                                          std::to_string((int)info.width));
                }
                // Transform fields are always refreshed. A missing layer gets
                // neutral defaults instead of retaining the previous query.
                vars_[nm + ".xscale"] = std::to_string(static_cast<int>(std::lround(info.xscale)));
                vars_[nm + ".yscale"] = std::to_string(static_cast<int>(std::lround(info.yscale)));
                vars_[nm + ".rotate"] = std::to_string(static_cast<int>(std::lround(info.rotate)));
                vars_[nm + ".alpha"] = std::to_string(static_cast<int>(std::lround(info.alpha)));
                if (field("style") == "map") {
                    // style='map' also exposes a real dotted Lua table for
                    // scripts that read t.ly.xscale directly, rather than
                    // querying the string-backed e:var('t.ly.xscale') key.
                    lua_pushvalue(L, LUA_GLOBALSINDEX);
                    bool valid = true;
                    size_t start = 0;
                    while (valid) {
                        const size_t dot = nm.find('.', start);
                        const std::string part = nm.substr(start, dot - start);
                        if (part.empty()) {
                            valid = false;
                            break;
                        }
                        lua_getfield(L, -1, part.c_str());
                        if (!lua_istable(L, -1)) {
                            lua_pop(L, 1);
                            lua_newtable(L);
                            lua_pushvalue(L, -1);
                            lua_setfield(L, -3, part.c_str());
                        }
                        if (dot == std::string::npos) break;
                        start = dot + 1;
                    }
                    if (valid) {
                        auto number = [&](const char *key, float value) {
                            lua_pushnumber(L, value);
                            lua_setfield(L, -2, key);
                        };
                        if (info.found) {
                            number("left", info.left);
                            number("top", info.top);
                            number("width", info.width);
                            number("height", info.height);
                        }
                        number("xscale", info.xscale);
                        number("yscale", info.yscale);
                        number("rotate", info.rotate);
                        number("alpha", info.alpha);
                    }
                    lua_pop(L, 1);
                }
            }
        } else {
            auto it = sysvals_.find(sys);
            vars_[name] = it == sysvals_.end() ? sys
                                               : it->second;
        }
    }
    lua_pop(L, 2);
    return true;
}

bool LuaEngine::TagDebugRaw(lua_State *L) {
    lua_getfield(L, 2, "mode");
    lua_getfield(L, 2, "level");
    debug_mode_ = static_cast<int>(lua_tointeger(L, -2));
    debug_level_ = static_cast<int>(lua_tointeger(L, -1));
    lua_pushinteger(L, debug_mode_);
    lua_setglobal(L, "DEBUG_MODE");
    lua_pushinteger(L, debug_level_);
    lua_setglobal(L, "DEBUG_LEVEL");
    lua_pop(L, 2);
    Log(kLogInfo, "debug tag: mode=" + std::to_string(debug_mode_) +
                      " level=" + std::to_string(debug_level_));
    return true;
}

// [debugprint level=N data=...] — core gates script diagnostics on the
// [debug] configuration (mode != 0 and level <= configured level) and logs
// the payload at info level. With the default mode 0 nothing is emitted;
// the tag is still consumed so it never becomes an unknown-native-tag WARN.
bool LuaEngine::TagDebugPrint(const std::string &tag, TagAttrs &m) {
    (void)tag;
    int level = 0;
    if (const auto it = m.find("level"); it != m.end())
        level = std::atoi(it->second.c_str());
    const std::string data = m.count("data") ? m.at("data") : std::string();
    if (debug_mode_ != 0 && level <= debug_level_)
        Log(kLogInfo, "[debugprint] " + data);
    return true;
}

} // namespace artc
