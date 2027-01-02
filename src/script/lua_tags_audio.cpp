// lua_tags_audio.cpp — BGM / SE / voice playback tags.
//
// BGM uses one logical channel; SE/voice use numbered channels. The engine
// owns fades and crossfades; backends only output individual tracks.
// The 13 playback/stop/fade/pan names share one handler because their
// parameters (channel routing, time, gain) are computed from the same
// attribute set.
#include "script/lua_engine.h"
#include "audio/audio.h"
#include "audio/audio_channels.h"
#include "log/logger.h"
#include <algorithm>
#include <cstdlib>
#include <string>

namespace artc {

bool LuaEngine::TagAudio(const std::string &tag, TagAttrs &m) {
    if (tag == "/voice") return true; // VoiceEnd is a no-op in the reference.
    if (!sounds_) return false;
    const bool voice = tag == "voice";
    const bool bgm = tag == "splay" || tag == "sxfade" ||
                     tag == "sstop" || tag == "sfade" || tag == "span";
    const bool play = tag == "splay" || tag == "sxfade" ||
                      tag == "seplay" || tag == "voplay" ||
                      tag == "vbplay" || tag == "bplay" || tag == "s2play" ||
                      voice;
    std::string channel;
    if (voice) {
        channel = (m.count("id") && !m.at("id").empty())
                      ? m.at("id")
                      : "voice:" + std::to_string(++voice_serial_);
    } else {
        channel = bgm ? "bgm" : (m.count("id") ? m.at("id") : "0");
    }
    const int time = m.count("time") ? std::max(0, std::atoi(m.at("time").c_str())) : 0;
    const int gain = m.count("gain") ? std::atoi(m.at("gain").c_str()) :
                     (m.count("volume") ? std::atoi(m.at("volume").c_str()) : 1000);
    const double now = NowMs();
    if (voice || tag == "voplay" || tag == "vbplay" || tag == "vstop" ||
        tag == "vfade" || tag == "vpan")
        voice_channels_[channel] = true;
    else if (tag == "seplay" || tag == "sestop" || tag == "sefade" ||
             tag == "sepan")
        voice_channels_[channel] = false;
    // e:set*Volume group gains scale the script's 0..1000 target gain at the
    // tag boundary (BGM: master*bgm, SE: master*se, voice: master*voice).
    // channel_base_gain_ remembers the unscaled target so a setter can
    // retarget an already-playing track; with all volumes at 1.0 the passed
    // gain is bit-for-bit the legacy value.
    auto fade_to = [&](const std::string &target_channel, int target_gain) {
        const int effective =
            ScaleGain(target_gain, ChannelVolumeMultiplier(target_channel));
        sounds_->Fade(target_channel, effective, time, now);
        if (sounds_->IsPlaying(target_channel))
            channel_base_gain_[target_channel] = target_gain;
    };
    if (play) {
        if (m.count("file") && !m.at("file").empty()) {
            const bool loop = m.count("loop") ? m.at("loop") == "1" : bgm;
            const int effective = ScaleGain(gain, ChannelVolumeMultiplier(channel));
            if (sounds_->Play(channel, ResolvePackPath(m.at("file")),
                              loop, effective, time, now, tag == "sxfade"))
                channel_base_gain_[channel] = gain;
            if (m.count("pan") && !m.at("pan").empty())
                sounds_->Pan(channel, std::atoi(m.at("pan").c_str()), time, now);
        }
        return true;
    }
    if (tag == "sfadein") {
        fade_to("bgm", 1000);
        return true;
    }
    if (tag == "sfadeout") {
        fade_to("bgm", 0);
        return true;
    }
    if (tag == "sefadein" || tag == "sefadeout") {
        fade_to(channel, tag == "sefadein" ? 1000 : 0);
        return true;
    }
    if (tag == "sstop" || tag == "sestop" || tag == "vstop") {
        sounds_->Stop(channel, time, now);
        channel_base_gain_.erase(channel);
        return true;
    }
    if (tag == "sfade" || tag == "sefade" || tag == "vfade") {
        fade_to(channel, gain);
        return true;
    }
    if (tag == "span" || tag == "sepan" || tag == "vpan") {
        sounds_->Pan(channel, std::atoi(m["pan"].c_str()), time, now);
        return true;
    }
    return true;
}

bool LuaEngine::TagAllSoundStopRaw(lua_State *L) {
    voice_channels_.clear();
    channel_base_gain_.clear();
    if (audio_) audio_->StopAll();
    return true;
}

} // namespace artc
