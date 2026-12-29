#pragma once

#include <QString>

#include <atomic>
#include <cstdint>
#include <functional>
#include <thread>

namespace dr {

struct AudioCaptureConfig {
    QString deviceId;  // empty means the current default render device
    bool microphone = false;
    bool synthesizeSilence = true;
    unsigned processId = 0;
    bool excludeProcess = false;
    QString processName, expectedPath;
};

// Receives interleaved float32 samples in the device mix format. captureTimeNs
// is taken from the shared monotonic clock supplied to start().
using AudioDataCallback =
    std::function<void(const float* samples, int frames, int channels, int sampleRate,
                       int64_t captureTimeNs)>;

// The recorder owns endpoints independently of its AAC output layout.
class AudioInput {
public:
    virtual ~AudioInput() = default;
    virtual bool start(const AudioCaptureConfig&, std::function<int64_t()>, AudioDataCallback, QString*) = 0;
    virtual void stop() = 0;
    virtual bool isRunning() const = 0;
    virtual QString deviceName() const = 0;
};

// WASAPI loopback capture of the system render stream. Capture runs on its own
// thread with COM initialised as MTA; the callback is invoked on that thread.
class WasapiLoopback final : public AudioInput {
public:
    WasapiLoopback();
    ~WasapiLoopback() override;

    WasapiLoopback(const WasapiLoopback&) = delete;
    WasapiLoopback& operator=(const WasapiLoopback&) = delete;

    // clockNs must be safe to call from the capture thread and return the same
    // monotonic origin as the video timeline.
    bool start(const AudioCaptureConfig& config, std::function<int64_t()> clockNs,
               AudioDataCallback callback, QString* error) override;
    void stop() override;

    bool isRunning() const override { return m_running.load(std::memory_order_relaxed); }
    QString deviceName() const override;
    QString lastError() const;

private:
    void threadMain();

    std::thread m_thread;
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_stopRequested{false};
    std::atomic<bool> m_startupDone{false};
    std::atomic<bool> m_startupOk{false};
    QString m_deviceId;
    bool m_microphone = false;
    QString m_expectedPath;
    unsigned m_processId = 0;
    bool m_excludeProcess = false;
    bool m_synthesizeSilence = true;
    std::function<int64_t()> m_clockNs;
    AudioDataCallback m_callback;

    mutable QString m_deviceName;
    mutable QString m_lastError;
};

}  // namespace dr
