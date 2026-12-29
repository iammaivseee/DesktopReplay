#pragma once

#include "encode/AudioEncoder.hpp"
#include "settings/PerformanceProfile.hpp"
#include "replay/GpuLoad.hpp"
#include "replay/MemoryBudget.hpp"
#include "encode/VideoEncoder.hpp"
#include "replay/ReplayBuffer.hpp"

#include <d3d11.h>
#include <wrl/client.h>
#include <QElapsedTimer>
#include <QImage>
#include <QSize>
#include <QString>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <memory>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace dr {

class AudioInput;
class RecoveringInput;
class AudioMixer;

struct ReplayEngineConfig {
    QSize size;
    int fps = 30;
    int bitrateKbps = 12000;
    int maxBitrateKbps = 0;
    int quality = 23;
    int rateControl = 0;
    int gopSeconds = 2;
    QString preferredEncoder;
    unsigned captureVendorId = 0;
    PerformanceProfile profile = PerformanceProfile::Balanced;
    QString codec = QStringLiteral("h264");

    // On hybrid laptops, prefer the integrated display adapter in Auto mode.
    // Explicit user choices and the existing FFmpeg fallback chain still apply.
    QString encoderForCapture() const {
        if (!preferredEncoder.isEmpty()) return preferredEncoder;
        switch (captureVendorId) {
        case 0x8086: return QStringLiteral("h264_qsv");
        case 0x10de: return QStringLiteral("h264_nvenc");
        case 0x1002: return QStringLiteral("h264_amf");
        default: return {};
        }
    }
    double bufferSeconds = 60.0;
    size_t memoryLimitBytes = 0;

    bool systemAudioEnabled = false;
    unsigned audioPid = 0, chatPid = 0;
    int chatVolume = 100;
    QString chatProcessName, chatPath, audioPath;
    bool excludeAudioPid = false;
    QString audioProcessName;
    unsigned talkKey = 0;
    QString audioDeviceId;  // empty means the default render endpoint
    int audioSampleRate = 48000;
    int audioChannels = 2;
    int audioBitrateKbps = 192;
    int audioVolume = 100;
    bool mergeAudio = true;
    bool microphoneEnabled = false;
    QString microphoneDeviceId;
    int microphoneVolume = 100;
    bool noiseSuppression = false;
    bool echoCancellation = false;
};

// Records the desktop into RAM: capture frames are submitted from the capture
// thread, a worker thread encodes at a fixed frame rate (duplicating the last
// frame when the desktop is static) and stores packets in a GOP-aligned replay
// buffer. Nothing is written to disk until saveSnapshot() is called.
class ReplayEngine {
public:
    using InputFactory = std::function<std::unique_ptr<AudioInput>()>;
    explicit ReplayEngine(InputFactory factory = {});
    ~ReplayEngine();

    ReplayEngine(const ReplayEngine&) = delete;
    ReplayEngine& operator=(const ReplayEngine&) = delete;

    bool start(const ReplayEngineConfig& config, QString* error, ID3D11Device* captureDevice = nullptr);
    void stop();

    // Called from the capture thread. Only the newest frame is kept, so slow
    // encoding can never grow memory without bound.
    void submitFrame(const QImage& frame);
    bool gpuCandidate() const;
    enum FramePath { Unknown, Direct, Readback, Software };
    void noteFramePath(FramePath path) { m_path.store(path,std::memory_order_relaxed); }
    int framePath() const { return m_path.load(std::memory_order_relaxed); }
    int configuredFps() const { return m_config.fps; }
    bool queueLimited() const { return m_clock.nsecsElapsed() < m_throttleUntil.load(std::memory_order_relaxed); }
    int captureFps() const {
        return LoadHysteresis::fps(m_config.fps, m_gpuLoad.level(),
            queueLimited());
    }
    void reportCapturePressure(bool busy);
    void failCapture(const QString& reason);
    uint64_t encoderRestarts() const { return m_encoderRestarts.load(std::memory_order_relaxed); }
    double totalGpuLoad() const { return m_gpuLoad.total(); }
    double externalGpuLoad() const { return m_gpuLoad.percent(); }
    void monitorAdapter(LUID adapter);
    bool idle() const { return m_idle.load(std::memory_order_relaxed); }
    uint64_t supersededFrames() const { return m_superseded.load(std::memory_order_relaxed); }
    uint64_t busyFrames() const { return m_busyFrames.load(std::memory_order_relaxed); }
    uint64_t encodedFrames() const { return m_encodedFrames.load(std::memory_order_relaxed); }
    void setBufferLimits(double seconds, size_t bytes);
    void updateAvailableMemory(size_t availableMiB, size_t totalMiB);
    size_t effectiveLimit() const { return m_limitBytes.load(); }
    bool acceptsNv12() const;
    void submitNv12(QByteArray pixels);
    bool submitGpuFrame(ID3D11Device* device, std::shared_ptr<ID3D11Texture2D> texture, QString* error);

    // Remuxes the tail of the buffer to MP4 without stopping the encoder.
    bool saveSnapshot(double seconds, const QString& path, QString* error);

    // Freezes the requested tail into a packet list that stays valid after the
    // ring buffer moves on. Used by the asynchronous export queue.
    bool createSnapshot(double seconds, std::vector<ReplayPacketPtr>* packets,
                        VideoStreamInfo* streamInfo, QString* error) const;

    // Video + system audio variant. audioPackets may be empty when audio is
    // disabled or unavailable; audioStartPts is the audio tick corresponding to
    // the first video packet.
    bool createSnapshotWithAudio(double seconds, std::vector<ReplayPacketPtr>* packets,
                                 VideoStreamInfo* streamInfo,
                                 std::vector<ReplayPacketPtr>* audioPackets,
                                 AudioStreamInfo* audioInfo, int64_t* audioStartPts,
                                 QString* error, std::vector<ReplayPacketPtr>* micPackets = nullptr,
                                 std::vector<ReplayPacketPtr>* chatPackets = nullptr) const;

    ReplayBufferStats stats() const;
    QString encoderName() const;
    QSize frameSize() const { return m_config.size; }
    QString lastError() const;
    bool isRunning() const { return m_running.load(std::memory_order_relaxed); }
    uint64_t freshFrames() const { return m_freshFrames.load(std::memory_order_relaxed); }
    bool audioActive() const;
    bool chatActive() const;
    bool markMoment();
    std::vector<int> markersFor(const std::vector<ReplayPacketPtr>& packets) const;
    QString audioDeviceName() const;
    float gameLevel() const { return m_gameLevel.exchange(0.f); }
    float chatLevel() const { return m_chatLevel.exchange(0.f); }
    float microphoneLevel() const { return m_micLevel.exchange(0.0f); }
    void setMicrophoneVolume(int percent) { m_microphoneVolume.store(percent, std::memory_order_relaxed); }
    bool setMergeAudio(bool merge);
    void pollAudioInputs();
    bool microphoneActive() const;
    // Devices opened for this session, even if later disconnected.
    bool talkActive() const { return m_talking.load(std::memory_order_relaxed); }
    void setTalkKey(unsigned key) { m_talkKey = key; }
    bool recordedMicrophone() const { return bool(m_microphoneCapture); }
    bool recordedSystemAudio() const { return bool(m_audioCapture); }
    QString microphoneDeviceName() const;

private:
    std::unique_ptr<VideoEncoder> makeVideoEncoder(ID3D11Device* device, QString* error);
    void workerLoop();
    std::unique_ptr<AudioEncoder> makeAudioEncoder(ReplayBuffer& ring, QString* error);
    void audioLoop();
    int64_t m_audioNextPts = 0;

    std::atomic<int> m_path{Unknown};
    ReplayEngineConfig m_config;
    // Configured limit and pressure policy are owned by the application thread.
    // Packet callbacks only read the effective limits.
    std::atomic<double> m_duration{0};
    std::atomic<size_t> m_limitBytes{0};
    MemoryBudget m_budget;
    std::atomic<uint64_t> m_busyFrames{0}, m_encodedFrames{0}, m_superseded{0};
    QElapsedTimer m_clock;
    GpuLoad m_gpuLoad;

    std::unique_ptr<ReplayBuffer> m_buffer;
    std::unique_ptr<VideoEncoder> m_encoder;
    VideoStreamInfo m_streamInfo;
    QString m_encoderName;

    std::unique_ptr<ReplayBuffer> m_audioBuffer;
    std::unique_ptr<AudioEncoder> m_audioEncoder;
    std::unique_ptr<ReplayBuffer> m_micOnlyBuffer, m_chatBuffer;
    std::unique_ptr<AudioEncoder> m_chatEncoder;
    std::unique_ptr<RecoveringInput> m_chatCapture;
    std::unique_ptr<AudioEncoder> m_micOnlyEncoder;
    InputFactory m_inputFactory;
    std::unique_ptr<RecoveringInput> m_audioCapture;
    std::unique_ptr<RecoveringInput> m_microphoneCapture;
    std::unique_ptr<AudioMixer> m_audioMixer;
    std::thread m_audioThread;
    std::atomic<bool> m_audioStop{false};
    QString m_microphoneDeviceName;
    AudioStreamInfo m_audioInfo;
    QString m_audioDeviceName;

    mutable std::mutex m_mutex;
    std::condition_variable m_cv;
    QImage m_latestFrame;
    std::shared_ptr<ID3D11Texture2D> m_latestGpu;
    QByteArray m_latestNv12;
    Microsoft::WRL::ComPtr<ID3D11Device> m_gpuDevice;
    bool m_gpuAttempted = false;
    bool m_gpuActive = false;
    bool m_hasFrame = false;
    bool m_stopRequested = true;
    int64_t m_forcedKeyPts = -1; // Protected by m_mutex.
    QString m_lastError;

    std::mutex m_exportMutex;
    std::vector<int64_t> m_marks; // control thread only, in video ticks
    std::thread m_thread;
    std::atomic<bool> m_running{false};
    std::atomic<uint64_t> m_freshFrames{0};
    std::atomic<uint64_t> m_encoderRestarts{0};
    int m_busyStreak = 0; // Capture thread only.
    std::atomic<int64_t> m_throttleUntil{0};
    std::atomic<bool> m_idle{false};
    std::atomic<bool> m_audioActive{false};
    mutable std::atomic<float> m_micLevel{0.0f}, m_gameLevel{0.f}, m_chatLevel{0.f};
    std::atomic<unsigned> m_talkKey{0};
    std::atomic<bool> m_talking{false};
    std::atomic<int> m_microphoneVolume{100};
    std::atomic<int64_t> m_videoOriginNs{-1};
    std::atomic<uint64_t> m_audioCallbacks{0};
};

}  // namespace dr
