#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <mutex>
#include <vector>

struct SwrContext;

namespace dr {

// Up to three independently clocked inputs, resampled onto the video sample timeline.
// Missing input is silence; queued audio is bounded to two seconds per source.
class AudioMixer {
public:
    AudioMixer(int sampleRate, int channels);
    ~AudioMixer();
    bool push(int source, const float* samples, int frames, int channels, int sampleRate,
              int64_t startPts, float gain);
    std::vector<float> read(int64_t startPts, int frames);
    using Tracks = std::array<std::vector<float>, 3>;
    static void mixIntoPrimary(Tracks& tracks);
    Tracks readSeparate(int64_t startPts, int frames);
    void readSeparate(int64_t startPts, int frames, Tracks& output);

private:
    struct Block { int64_t pts; std::vector<float> samples; };
    struct Input {
        SwrContext* resampler = nullptr;
        int rate = 0;
        int channels = 0;
        int64_t nextPts = 0;
        bool anchored = false;
        std::deque<Block> blocks;
        std::vector<std::vector<float>> spare;
        size_t queued = 0;
    };
    int m_rate;
    int m_channels;
    int64_t m_readUntil = 0;
    std::array<Input, 3> m_inputs;
    std::mutex m_mutex;
};

} // namespace dr
