// lua_tags_layer.cpp — layer lifecycle, transforms, tweens, transitions.
//
// lyc/lyprop/lydel/lyedit drive layer state through the compositor;
// lytween/tweenset/anime animate it; trans/uitrans crossfade between
// retained frames; lyevent registers click/rollover handlers; lyshader
// loads the per-layer GLSL. lydel additionally drops the dependent state
// (videos / E-mote players / message pages / event registrations of the
// deleted subtree).
#include "script/lua_engine.h"
#include "render/compositor.h"
#include "render/emote_player.h"
#include "render/video_player.h"
#include "render/stb_image.h"
#include "log/logger.h"
#include <cstdlib>
#include <string>
#include <vector>

namespace artc {

bool LuaEngine::TagLyrenameRaw(lua_State *L) {
    lua_getfield(L, 2, "id");
    const char *id = lua_tostring(L, -1);
    lua_getfield(L, 2, "to");
    const char *to = lua_tostring(L, -1);
    if (id && to && compositor_) compositor_->RenameLayer(id, to);
    lua_pop(L, 2);
    return true;
}

bool LuaEngine::TagLyShader(const std::string &tag, TagAttrs &m) {
    if (!compositor_) return false;
    if(m.count("id") && m.count("file"))
        compositor_->LoadShader(m.at("id"),ResolvePackPath(m.at("file")));
    return true;
}

bool LuaEngine::TagLyEvent(const std::string &tag, TagAttrs &m) {
    if (!compositor_ || !m.count("id")) return false;
    // The framework emits multiple same-id lyevent tags per layer (click,
    // rollover, rollout; drag, dragout) — registrations are keyed by event
    // type, so siblings no longer overwrite each other and only a repeat of
    // the SAME type is ignored (mirrors l_lyevent). Dropping distinct types
    // lost the save/load screen's dragout handler: a thumbnail drag then
    // never re-enabled the buttons it disabled at drag start.
    const std::string ty = m.count("type") && !m["type"].empty() ? m["type"] : "click";
    if (ty != "click" && lyevents_.count(m["id"]) &&
        lyevents_.at(m["id"]).count(ty))
        return true;
    StoreLyevent(m["id"], {m.begin(), m.end()});
    return true;
}

bool LuaEngine::TagLyCreate(const std::string &tag, TagAttrs &m) {
    if (!compositor_ || !m.count("id") || !m.count("file")) return false;
    if (packs_) {
        compositor_->SetPackManager(packs_);
        // [lyc mask=] is a same-size grayscale image whose red channel
        // multiplies the stored image's alpha (core resolve_with_mask).
        // Passing it through the load path avoids decoding the base twice;
        // the following lyprop-visible "mask" parameter keeps it in ARCV.
        const std::string mask = m.count("mask") ? ResolvePackPath(m["mask"]) : "";
        if (compositor_->LoadImage(m["id"], ResolvePackPath(m["file"]), mask) &&
            m.count("mask")) {
            compositor_->SetProps(m["id"], {{"mask", mask}});
        }
    }
    return true;
}

bool LuaEngine::TagLyProp(const std::string &tag, TagAttrs &m) {
    if (!compositor_ || !m.count("id")) return false;
    if(m.count("intermediate_render_mask"))
        m["intermediate_render_mask"]=ResolvePackPath(m["intermediate_render_mask"]);
    compositor_->SetProps(m["id"], m);
    return true;
}

bool LuaEngine::TagTweenSet(const std::string &tag, TagAttrs &m) {
    if (!compositor_) return false;
    compositor_->BeginTweenSet();
    return true;
}

bool LuaEngine::TagTweenSetEnd(const std::string &tag, TagAttrs &m) {
    if (!compositor_) return false;
    compositor_->EndTweenSet(NowMs());
    return true;
}

// lytween — timed layer-property animation.
bool LuaEngine::TagLyTween(const std::string &tag, TagAttrs &m) {
    if (!compositor_ || !m.count("id")) return false;
    // KrKr2-Next: real tween (see Compositor::AddTween).
    compositor_->AddTween(m["id"], m, NowMs());
    return true;
}

bool LuaEngine::TagLyTweenDel(const std::string &tag, TagAttrs &m) {
    if (!compositor_ || !m.count("id")) return false;
    compositor_->DeleteTweens(m["id"]);
    return true;
}

bool LuaEngine::TagLyDel(const std::string &tag, TagAttrs &m) {
    if (!compositor_ || !m.count("id")) return false;
    compositor_->DeleteLayer(m["id"]);
    // Drop click handlers of the deleted subtree (like the title
    // button group "500"): otherwise stale buttons registered via
    // lyevent keep receiving hit-test hits inside the story.
    const std::string lid = m["id"];
    const std::string pre = lid + ".";
    for(auto it=videos_.begin();it!=videos_.end();) {
        if(it->first==lid || it->first.compare(0,pre.size(),pre)==0) it=videos_.erase(it);
        else ++it;
    }
    // E-mote players own their scene subtree; dropping the registry
    // entry alone would let the next frame re-create its layers under
    // a deleted parent.
    for(auto it=emotes_.begin();it!=emotes_.end();) {
        if(it->first==lid || it->first.compare(0,pre.size(),pre)==0) {
            it->second->RemoveLayers(*compositor_,it->first);
            it=emotes_.erase(it);
        } else ++it;
    }
    for (auto it = msg_text_.begin(); it != msg_text_.end();) {
        if (it->first == lid || it->first.compare(0, pre.size(), pre) == 0)
            it = msg_text_.erase(it);
        else ++it;
    }
    for (auto it = lyevents_.begin(); it != lyevents_.end();) {
        if (it->first == lid ||
            it->first.compare(0, pre.size(), pre) == 0)
            it = lyevents_.erase(it);
        else
            ++it;
    }
    return true;
}

bool LuaEngine::TagFlip(const std::string &tag, TagAttrs &m) {
    if (!compositor_) return false;
    compositor_->Draw();
    return true;
}

// [trans] — retain the previous scene and start its transition.
bool LuaEngine::TagTrans(const std::string &tag, TagAttrs &m) {
    (void)tag;
    if (!compositor_) return false;
    // Core TransHandler: type defaults to 1, time to 1000 ms, input to 1.
    // type=0 cuts with no transition or wait; only 1 (fade) and 2 (rule) run.
    const int type = m.count("type") ? std::atoi(m["type"].c_str()) : 1;
    const int time = m.count("time") ? std::atoi(m["time"].c_str())
                                     : 1000;
    int input = m.count("input") ? std::atoi(m["input"].c_str()) : 1;
    if (input < 0) input = 0;
    if (input > 2) input = 2;
    transition_input_ = input;
    if (type == 0 || time <= 0 || (type != 1 && type != 2)) {
        compositor_->CancelTransition();
        transition_wait_ = false;
        transition_waiting_ = false;
        return true;
    }
    // Rule images only participate in type=2; type=1 is always a plain fade.
    std::vector<uint8_t> rule;
    int rw = 0, rh = 0;
    if (type == 2) {
        const auto rit = m.find("rule");
        if (rit != m.end() && !rit->second.empty() && packs_) {
            std::vector<uint8_t> png;
            std::string path = ResolvePackPath(rit->second);
            if (!packs_->Read(path, png)) packs_->Read(path + ".png", png);
            if (!png.empty()) {
                int ch = 0;
                uint8_t *px = stbi_load_from_memory(png.data(), (int)png.size(), &rw, &rh, &ch, 1);
                if (px) {
                    rule.assign(px, px + static_cast<size_t>(rw) * rh);
                    stbi_image_free(px);
                } else {
                    rw = rh = 0;
                }
            }
        }
    }
    int vague = 0;
    if (m.count("vague")) vague = std::atoi(m["vague"].c_str());
    transition_wait_ = compositor_->BeginTransition(NowMs(), time, rule, rw, rh, vague);
    return true;
}

bool LuaEngine::TagLyEdit(const std::string &tag, TagAttrs &m) {
    if (!compositor_ || !m.count("id")) return false;
    // [lyedit mode=...] — permanent CPU pixel processing of the layer image
    // (core lyedit.rs). Negative/gray/sepia/add/multiply/blend; blend's
    // `file` is an overlay placed at (left, top), not a layer image reload.
    if (m.count("mode") && !m["mode"].empty()) {
        const int left = m.count("left") ? std::atoi(m["left"].c_str()) : 0;
        const int top = m.count("top") ? std::atoi(m["top"].c_str()) : 0;
        const std::string overlay = m.count("file") ? ResolvePackPath(m["file"]) : "";
        compositor_->EditLayerPixels(m["id"], m["mode"],
                                     m.count("color") ? m["color"] : "",
                                     overlay, left, top);
        return true;
    }
    // Replace a layer's image and/or restate its transform/alpha.
    if (m.count("file")) compositor_->LoadImage(m["id"], ResolvePackPath(m["file"]));
    std::map<std::string, std::string> props;
    for (const char *k : {"left", "top", "alpha", "clip", "xscale", "yscale"})
        if (m.count(k)) props[k] = m[k];
    if (!props.empty()) compositor_->SetProps(m["id"], props);
    return true;
}

bool LuaEngine::TagAnime(const std::string &tag, TagAttrs &m) {
    if (!compositor_) return false;
    const std::string id = m.count("id") ? m["id"] : "";
    const std::string mode = m.count("mode") ? m["mode"] : "init";
    const std::string file = m.count("file") ? ResolvePackPath(m["file"]) : "";
    const int time = std::atoi((m.count("time") ? m["time"]
                               : (m.count("0") ? m["0"] : "0")).c_str());
    const int loop = m.count("loop") ? std::atoi(m["loop"].c_str()) : -1;
    std::map<std::string, std::string> props;
    for (const char *k : {"left", "top", "alpha", "clip", "anchorx", "anchory",
                          "xscale", "yscale"})
        if (m.count(k)) props[k] = m[k];
    compositor_->SetAnimeFrame(id, mode, file, time, loop, props, NowMs());
    return true;
}

bool LuaEngine::TagUiTrans(const std::string &tag, TagAttrs &m) {
    if (!compositor_) return false;
    const std::string t = m.count("time") ? m["time"] : (m.count("0") ? m["0"] : "500");
    const int time = std::atoi(t.c_str());
    transition_input_ = 1;
    transition_wait_ = time > 0 &&
        compositor_->BeginTransition(NowMs(), time, {}, 0, 0, 0);
    return true;
}

bool LuaEngine::TagLyDrag(const std::string &tag, TagAttrs &m) {
    if (!compositor_ || !m.count("id")) return false;
    compositor_->SetProps(m["id"], {{"draggable", "1"}});
    return true;
}

bool LuaEngine::TagHide(const std::string &tag, TagAttrs &m) {
    (void)tag;
    if (!compositor_) return false;
    // Core apply_hide_config: allow enables/disables the hide role; window
    // (when given) replaces the layer list hidden while the mode is active.
    // The windows are not touched until role 3/4 (or [exec command=hide]).
    const bool allow = !m.count("allow") || m["allow"] != "0";
    hide_allowed_ = allow;
    if (m.count("window")) {
        const std::string &list = m.at("window");
        auto trim = [](std::string v) {
            size_t a = 0, b = v.size();
            while (a < b && std::isspace(static_cast<unsigned char>(v[a]))) ++a;
            while (b > a && std::isspace(static_cast<unsigned char>(v[b - 1]))) --b;
            return v.substr(a, b - a);
        };
        hide_window_.clear();
        size_t s = 0;
        while (s <= list.size()) {
            size_t e = list.find(',', s);
            std::string id = trim(list.substr(s, e == std::string::npos ? std::string::npos : e - s));
            if (!id.empty()) hide_window_.push_back(id);
            if (e == std::string::npos) break;
            s = e + 1;
        }
    }
    if (!allow && hide_active_) ExitHideMode();
    return true;
}

} // namespace artc
