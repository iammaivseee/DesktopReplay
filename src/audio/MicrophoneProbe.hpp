#pragma once

#include "audio/MicrophoneGain.hpp"
#include "audio/WasapiLoopback.hpp"
#include <chrono>
#include <memory>
#include <utility>

namespace dr {

// Short, explicit level test for an input that is not already being recorded.
// The worker owns startup and teardown even when cancelled during activation.
class MicrophoneProbe {
public:
    enum State { Opening, Listening, Failed, Closed };

    MicrophoneProbe(std::unique_ptr<AudioInput> input, QString id, int gain, std::function<bool()> gate)
        : m_gain(gain), m_worker([this, input=std::move(input), id=std::move(id),
                                 gate=std::move(gate)](std::stop_token stop) {
            using namespace std::chrono;
            const auto deadline = steady_clock::now() + seconds(15);
            AudioCaptureConfig config;
            config.deviceId = id;
            config.microphone = true;
            config.synthesizeSilence = false;
            const auto clock = [] { return duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count(); };
            auto level = [this,gate,stop](const float* data, int frames, int channels, int, int64_t) {
                if (stop.stop_requested() || !data || frames<=0 || channels<=0 || !gate()) return;
                float peak = 0;
                for (size_t i=0; i<size_t(frames)*channels; ++i)
                    if (std::isfinite(data[i])) peak = std::max(peak, std::abs(data[i]));
                peak = applyMicrophoneVolume(std::span<float>(&peak,1), m_gain.load());
                float previous = m_peak.load();
                while (peak>previous && !m_peak.compare_exchange_weak(previous,peak)) {}
            };
            try {
                QString error;
                if (!stop.stop_requested() && input->start(config,clock,level,&error)) {
                    m_state = Listening;
                    while (!stop.stop_requested() && steady_clock::now()<deadline && input->isRunning())
                        std::this_thread::sleep_for(milliseconds(20));
                }
            } catch (...) {
                // A failed probe never changes the recorder or selected device.
            }
            input->stop();
            m_state = (stop.stop_requested() || steady_clock::now()>=deadline) ? Closed : Failed;
        }) {}

    void cancel() { m_worker.request_stop(); }
    State state() const { return m_state.load(); }
    void setGain(int value) { m_gain = value; }
    float takePeak() { return m_peak.exchange(0); }

private:
    std::atomic<int> m_gain;
    std::atomic<float> m_peak{0};
    std::atomic<State> m_state{Opening};
    std::jthread m_worker; // joins before the atomics are destroyed
};

} // namespace dr
