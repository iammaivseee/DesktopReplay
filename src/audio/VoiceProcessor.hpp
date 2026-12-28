#pragma once

#include <speex/speex_echo.h>
#include <speex/speex_preprocess.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace dr {
// Operates on synchronised 10 ms blocks from AudioMixer, on the audio thread.
class VoiceProcessor {
public:
    VoiceProcessor(int rate, int channels, int frames, bool noise, bool echo)
        : m_channels(channels), m_frames(frames), m_mic(frames), m_ref(frames), m_out(frames)
    {
        if (echo) {
            m_echo = speex_echo_state_init(frames, rate / 5);
            if (m_echo) speex_echo_ctl(m_echo, SPEEX_ECHO_SET_SAMPLING_RATE, &rate);
        }
        if (noise || m_echo) {
            m_pre = speex_preprocess_state_init(frames, rate);
            if (m_pre) {
                int enabled = noise ? 1 : 0;
                speex_preprocess_ctl(m_pre, SPEEX_PREPROCESS_SET_DENOISE, &enabled);
                if (m_echo) speex_preprocess_ctl(m_pre, SPEEX_PREPROCESS_SET_ECHO_STATE, m_echo);
            }
        }
    }
    ~VoiceProcessor() {
        if (m_pre) speex_preprocess_state_destroy(m_pre);
        if (m_echo) speex_echo_state_destroy(m_echo);
    }
    VoiceProcessor(const VoiceProcessor&) = delete;
    VoiceProcessor& operator=(const VoiceProcessor&) = delete;
    bool ready(bool noise, bool echo) const { return (!noise || m_pre) && (!echo || (m_echo && m_pre)); }
    void process(const std::vector<float>& reference, std::vector<float>& mic) {
        if (!m_echo && !m_pre) return;
        const auto pcm = [](float v) { return static_cast<spx_int16_t>(std::lround(std::clamp(std::isfinite(v) ? v : 0.0f, -1.0f, 1.0f) * 32767.0f)); };
        for (int i = 0; i < m_frames; ++i) {
            float a = 0, b = 0;
            for (int c = 0; c < m_channels; ++c) { a += mic[i * m_channels + c]; b += reference[i * m_channels + c]; }
            m_mic[i] = pcm(a / m_channels); m_ref[i] = pcm(b / m_channels);
        }
        const bool silent = std::all_of(m_mic.begin(), m_mic.end(), [](auto s) { return s == 0; });
        if (m_echo) { speex_echo_cancellation(m_echo, m_mic.data(), m_ref.data(), m_out.data()); m_mic.swap(m_out); }
        if (m_pre) speex_preprocess_run(m_pre, m_mic.data());
        // Advance the adaptive filters, but keep fully muted blocks silent
        // even if the previous frame or the echo reference has a tail.
        if (silent) {
            std::fill(mic.begin(), mic.end(), 0.0f);
            return;
        }
        for (int i = 0; i < m_frames; ++i)
            for (int c = 0; c < m_channels; ++c) mic[i * m_channels + c] = m_mic[i] / 32768.0f;
    }
private:
    int m_channels, m_frames;
    std::vector<spx_int16_t> m_mic, m_ref, m_out;
    SpeexEchoState* m_echo = nullptr;
    SpeexPreprocessState* m_pre = nullptr;
};
}
