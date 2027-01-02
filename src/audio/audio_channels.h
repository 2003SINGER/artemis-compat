#pragma once

#include "audio/audio.h"
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace artc {

// Script channels and envelopes belong to the engine, independent of the
// output API. A replaced BGM may keep playing while its successor fades in.
class AudioChannels {
public:
    explicit AudioChannels(Audio& output) : output_(output) {}
    bool Play(const std::string& channel, const std::string& file, bool loop,
              int gain, int time_ms, double now_ms, bool crossfade = false);
    void Stop(const std::string& channel, int time_ms, double now_ms);
    void Fade(const std::string& channel, int gain, int time_ms, double now_ms);
    void Pan(const std::string& channel, int pan, int time_ms, double now_ms);
    bool IsPlaying(const std::string& channel) const;
    // Current audible track of one logical channel as target values (not the
    // transient fade envelope). Returns false for a stopped/retiring/missing
    // channel or a backend that no longer reports the track as playing.
    struct ChannelSnapshot {
        std::string channel;
        std::string file;
        bool loop = false;
        int gain = 0;
        int pan = 0;
    };
    bool SnapshotChannel(const std::string& channel,
                         ChannelSnapshot& out) const;
    // All currently audible non-BGM channels as target snapshots, ordered by
    // logical channel id (std::map order). Stable for get_sound_info's
    // pseudo-array; BGM is queried separately through SnapshotChannel("bgm").
    std::vector<ChannelSnapshot> ActiveChannels() const;
    void Update(double now_ms);
    // Drop all channel state (the [alldelete] tag): stop nothing at the output
    // — the caller does Audio::StopAll — and forget voices/current files so
    // the next play starts from a clean slate.
    void Reset();

private:
    struct Ramp {
        double start = 0, duration = 0;
        float from = 0, to = 0;
        float At(double now) const;
        bool Done(double now) const { return now >= start + duration; }
    };
    struct Voice {
        std::string channel;
        std::string file;
        bool loop = false;
        Ramp gain, pan;
        int last_gain = -1, last_pan = 2001;
        bool stopping = false;
    };
    Audio& output_;
    uint64_t serial_ = 0;
    std::map<std::string, Voice> voices_;
    std::map<std::string, std::string> current_;
};

} // namespace artc
