#pragma once

#include "encode/AudioEncoder.hpp"
#include "encode/VideoEncoder.hpp"
#include "replay/ReplayBuffer.hpp"

#include <d3d11.h>
#include <wrl/client.h>
#include <QElapsedTimer>
#include <QImage>
#include <QSize>
#include <QString>

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace dr {

class WasapiLoopback;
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
    double bufferSeconds = 60.0;
    size_t memoryLimitBytes = 0;

    bool systemAudioEnabled = false;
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
    ReplayEngine();
    ~ReplayEngine();

    ReplayEngine(const ReplayEngine&) = delete;
    ReplayEngine& operator=(const ReplayEngine&) = delete;

    bool start(const ReplayEngineConfig& config, QString* error);
    void stop();

    // Called from the capture thread. Only the newest frame is kept, so slow
    // encoding can never grow memory without bound.
    void submitFrame(const QImage& frame);
    bool gpuCandidate() const;
    bool submitGpuFrame(ID3D11Device* device, ID3D11Texture2D* texture, QString* error);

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
                                 QString* error, std::vector<ReplayPacketPtr>* micPackets = nullptr) const;

    ReplayBufferStats stats() const;
    QString encoderName() const;
    QSize frameSize() const { return m_config.size; }
    QString lastError() const;
    bool isRunning() const { return m_running.load(std::memory_order_relaxed); }
    bool audioActive() const;
    QString audioDeviceName() const;
    float microphoneLevel() const { return m_micLevel.exchange(0.0f); }
    bool microphoneActive() const;
    QString microphoneDeviceName() const;

private:
    std::unique_ptr<VideoEncoder> makeVideoEncoder(ID3D11Device* device, QString* error);
    void workerLoop();
    void audioLoop();

    ReplayEngineConfig m_config;
    QElapsedTimer m_clock;

    std::unique_ptr<ReplayBuffer> m_buffer;
    std::unique_ptr<VideoEncoder> m_encoder;
    VideoStreamInfo m_streamInfo;
    QString m_encoderName;

    std::unique_ptr<ReplayBuffer> m_audioBuffer;
    std::unique_ptr<AudioEncoder> m_audioEncoder;
    std::unique_ptr<ReplayBuffer> m_micBuffer;
    std::unique_ptr<AudioEncoder> m_micEncoder;
    std::unique_ptr<WasapiLoopback> m_audioCapture;
    std::unique_ptr<WasapiLoopback> m_microphoneCapture;
    std::unique_ptr<AudioMixer> m_audioMixer;
    std::thread m_audioThread;
    std::atomic<bool> m_audioStop{false};
    QString m_microphoneDeviceName;
    AudioStreamInfo m_audioInfo;
    QString m_audioDeviceName;
    std::vector<float> m_audioScratch;

    mutable std::mutex m_mutex;
    std::condition_variable m_cv;
    QImage m_latestFrame;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_latestGpu;
    Microsoft::WRL::ComPtr<ID3D11Device> m_gpuDevice;
    bool m_gpuAttempted = false;
    bool m_gpuActive = false;
    bool m_hasFrame = false;
    bool m_stopRequested = true;
    QString m_lastError;

    std::mutex m_exportMutex;
    std::thread m_thread;
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_audioActive{false};
    mutable std::atomic<float> m_micLevel{0.0f};
    std::atomic<int64_t> m_videoOriginNs{-1};
    std::atomic<uint64_t> m_audioCallbacks{0};
    std::atomic<bool> m_audioTimelineLogged{false};
};

}  // namespace dr
