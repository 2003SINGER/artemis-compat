#include "audio/audio.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <thread>

namespace {

void Check(bool ok, const char* message) {
    if (!ok) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

class ToneStream final : public artc::PcmStream {
public:
    ToneStream(int rate, uint64_t frames, bool loop)
        : rate_(rate), total_(frames), loop_(loop) {}

    size_t ReadStereo(int16_t* output, size_t frames) override {
        if (!loop_ && position_ >= total_) return 0;
        size_t count = frames;
        if (!loop_) count = static_cast<size_t>(std::min<uint64_t>(count, total_ - position_));
        for (size_t i = 0; i < count; ++i) {
            const uint64_t frame = position_ + i;
            const int16_t sample = (frame % static_cast<uint64_t>(rate_)) <
                                           static_cast<uint64_t>(rate_ / 2)
                                       ? 4000
                                       : -4000;
            output[i * 2] = sample;
            output[i * 2 + 1] = sample;
        }
        position_ += count;
        return count;
    }
    int SampleRate() const override { return rate_; }
    uint64_t FrameCount() const override { return total_; }
    bool Ended() const override { return !loop_ && position_ >= total_; }

private:
    int rate_;
    uint64_t total_;
    bool loop_;
    uint64_t position_ = 0;
};

}  // namespace

int main() {
#if defined(_WIN32)
    _putenv_s("SDL_AUDIODRIVER", "dummy");
#else
    setenv("SDL_AUDIODRIVER", "dummy", 1);
#endif
    // SDL's dummy driver exposes a single device at a time. Real PulseAudio
    // and PipeWire allow the per-voice devices used by Audio, and the X55
    // run covers concurrent voices; this regression keeps one device active
    // so it can exercise the callback, wait state and lifecycle under dummy.
    artc::Audio audio;
    audio.Init(nullptr);

    Check(audio.PlayStream("bgm", std::make_unique<ToneStream>(44100, 44100 * 100, true), 1000),
          "SDL backend starts a looping voice");
    Check(audio.IsPlaying("bgm"), "looping SDL voice reports playing");
    double ms = -1;
    for (int i = 0; i < 150 && ms <= 10; ++i) {
        ms = audio.PlaybackMs("bgm");
        if (ms <= 10) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    Check(ms > 10, "SDL callback advances the presentation clock");
    audio.SetVolume("bgm", 400);
    audio.SetPan("bgm", -1000);
    audio.SetVolume("missing", 100);
    audio.SetPan("missing", 100);

    audio.PauseAll();
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    const double paused_at = audio.PlaybackMs("bgm");
    std::this_thread::sleep_for(std::chrono::milliseconds(160));
    const double paused_later = audio.PlaybackMs("bgm");
    Check(paused_later - paused_at < 60.0, "PauseAll freezes the SDL callback clock");
    audio.ResumeAll();
    for (int i = 0; i < 150 && audio.PlaybackMs("bgm") <= paused_later + 5; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    Check(audio.PlaybackMs("bgm") > paused_later + 5, "ResumeAll restarts the paused clock");
    audio.Stop("bgm");
    Check(!audio.IsPlaying("bgm"), "Stop removes one voice");
    audio.Stop("missing");
    std::this_thread::sleep_for(std::chrono::milliseconds(80));

    audio.PauseAll();
    Check(audio.PlayStream("paused", std::make_unique<ToneStream>(48000, 12000, false), 1000),
          "voice can be created while paused");
    Check(audio.PlaybackMs("paused") < 0, "paused voice has no presentation clock yet");
    audio.ResumeAll();
    for (int i = 0; i < 150 && audio.PlaybackMs("paused") < 0; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    Check(audio.PlaybackMs("paused") >= 0, "ResumeAll starts voices created while paused");
    bool ended = false;
    for (int i = 0; i < 300; ++i) {
        if (!audio.IsPlaying("paused")) {
            ended = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    Check(ended, "non-looping SDL voice finishes and reports not playing");
    Check(audio.PlaybackMs("paused") > 0, "finished voice keeps its presentation clock");
    audio.Stop("paused");
    std::this_thread::sleep_for(std::chrono::milliseconds(80));

    Check(audio.PlayStream("temp", std::make_unique<ToneStream>(44100, 44100, true), 500),
          "voice opens before StopAll");
    audio.StopAll();
    Check(!audio.IsPlaying("temp"), "StopAll removes all voices");
    audio.StopAll();
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    Check(audio.PlayStream("after", std::make_unique<ToneStream>(44100, 44100, true), 1000),
          "backend remains usable after StopAll");
    audio.Stop("after");
    Check(!audio.IsPlaying("after"), "Stop removes one voice");
    audio.Shutdown();
    std::cout << "sdl audio regressions passed\n";
    return 0;
}
