#include "replay/ReplayEngine.hpp"
#include "audio/VoiceProcessor.hpp"

#include "audio/WasapiLoopback.hpp"
#include "audio/AudioMixer.hpp"
#include "diagnostics/Logger.hpp"
#include "replay/SnapshotExporter.hpp"

extern "C" {
#include <libavcodec/packet.h>
}

#include <algorithm>
#include <cmath>
#include <chrono>
#include <utility>

namespace dr {

ReplayEngine::ReplayEngine() = default;

ReplayEngine::~ReplayEngine()
{
    stop();
}

bool ReplayEngine::start(const ReplayEngineConfig& config, QString* error)
{
    if (error != nullptr) {
        error->clear();
    }
    auto fail = [error](const QString& message) {
        if (error != nullptr) {
            *error = message;
        }
        return false;
    };

    if (m_thread.joinable()) {
        return fail(QStringLiteral("The replay engine is already running"));
    }
    if (config.size.isEmpty() || config.size.width() <= 0 || config.size.height() <= 0) {
        return fail(QStringLiteral("The replay frame size is invalid"));
    }
    if (config.fps <= 0 || config.fps > 240) {
        return fail(QStringLiteral("The replay frame rate is invalid"));
    }
    if (config.bufferSeconds <= 0.0) {
        return fail(QStringLiteral("The replay buffer duration must be positive"));
    }

    m_config = config;
    m_buffer = std::make_unique<ReplayBuffer>(1, config.fps);
    m_lastError.clear();
    m_hasFrame = false;
    m_videoOriginNs.store(-1, std::memory_order_relaxed);
    m_audioCallbacks.store(0, std::memory_order_relaxed);
    m_audioTimelineLogged.store(false, std::memory_order_relaxed);

    m_gpuAttempted = false;
    m_gpuActive = false;
    m_latestGpu.Reset(); m_gpuDevice.Reset();
    m_encoder = makeVideoEncoder(nullptr, error);
    if (!m_encoder) {
        m_buffer.reset();
        return false;
    }

    m_encoderName = m_encoder->encoderName();
    m_streamInfo = m_encoder->streamInfo();

    m_clock.start();

    if (config.systemAudioEnabled || config.microphoneEnabled) {
        m_audioBuffer =
            std::make_unique<ReplayBuffer>(1, config.audioSampleRate, /*gopAligned=*/false);

        AudioEncoderConfig audioConfig;
        audioConfig.sampleRate = config.audioSampleRate;
        audioConfig.channels = config.audioChannels;
        audioConfig.bitrateKbps = config.audioBitrateKbps;
        audioConfig.onPacket = [this](const AVPacket& packet) {
            if (m_audioBuffer == nullptr) {
                return;
            }
            m_audioBuffer->push(packet, m_clock.nsecsElapsed(), 1);
            m_audioBuffer->trim(m_config.bufferSeconds, size_t{64} * 1024u * 1024u);
        };

        QString audioError;
        m_audioEncoder = AudioEncoder::create(audioConfig, &audioError);
        if (m_audioEncoder) {
            m_audioInfo = m_audioEncoder->streamInfo();
            if (!config.mergeAudio && config.microphoneEnabled) {
                m_micBuffer = std::make_unique<ReplayBuffer>(1, config.audioSampleRate, false);
                audioConfig.onPacket = [this](const AVPacket& packet) {
                    if (m_micBuffer) {
                        m_micBuffer->push(packet, m_clock.nsecsElapsed(), 1);
                        m_micBuffer->trim(m_config.bufferSeconds, size_t{64} * 1024u * 1024u);
                    }
                };
                m_micEncoder = AudioEncoder::create(audioConfig, &audioError);
                if (!m_micEncoder) {
                    if (error) *error = audioError;
                    m_micBuffer.reset();
                    m_audioEncoder.reset();
                    m_audioBuffer.reset();
                    m_encoder.reset();
                    m_buffer.reset();
                    return false;
                }
            }
            m_audioMixer = std::make_unique<AudioMixer>(config.audioSampleRate, config.audioChannels);
            auto startInput = [this, &audioError](bool microphone) {
                auto& capture = microphone ? m_microphoneCapture : m_audioCapture;
                capture = std::make_unique<WasapiLoopback>();
                AudioCaptureConfig inputConfig;
                inputConfig.deviceId = microphone ? m_config.microphoneDeviceId : m_config.audioDeviceId;
                inputConfig.microphone = microphone;
                inputConfig.synthesizeSilence = false;
                auto callback = [this, microphone](const float* samples, int frames, int channels,
                                                   int rate, int64_t captureTimeNs) {
                    m_audioCallbacks.fetch_add(1, std::memory_order_relaxed);
                    const int64_t origin = m_videoOriginNs.load(std::memory_order_relaxed);
                    if (origin < 0) return;
                    const int64_t pts = static_cast<int64_t>(
                        static_cast<double>(captureTimeNs - origin) * m_config.audioSampleRate / 1e9);
                    const float gain = std::clamp((microphone ? m_config.microphoneVolume
                                                            : m_config.audioVolume) / 100.0f, 0.0f, 1.0f);
                    if (microphone) {
                        float peak = 0.0f;
                        for (int i = 0; i < frames * channels; ++i)
                            if (std::isfinite(samples[i])) peak = std::max(peak, std::abs(samples[i]) * gain);
                        peak = std::min(peak, 1.0f);
                        float previous = m_micLevel.load(std::memory_order_relaxed);
                        while (peak > previous && !m_micLevel.compare_exchange_weak(previous, peak, std::memory_order_relaxed)) {}
                    }
                    if (!m_audioMixer->push(microphone ? 1 : 0, samples, frames, channels, rate, pts, gain))
                        DR_LOG_WARN("Could not resample audio input");
                };
                if (!capture->start(inputConfig, [this] { return m_clock.nsecsElapsed(); },
                                    callback, &audioError)) {
                    DR_LOG_WARN("{} capture unavailable: {}", microphone ? "Microphone" : "System audio",
                                audioError.toStdString());
                    if (microphone) m_microphoneDeviceName = audioError;
                    else m_audioDeviceName = audioError;
                    capture.reset();
                } else {
                    if (microphone) m_microphoneDeviceName = capture->deviceName();
                    else m_audioDeviceName = capture->deviceName();
                }
            };
            if (config.systemAudioEnabled) startInput(false);
            if (config.microphoneEnabled) startInput(true);
            if (m_audioCapture || m_microphoneCapture) {
                m_audioActive.store(true, std::memory_order_relaxed);
                m_audioStop.store(false, std::memory_order_relaxed);
                m_audioThread = std::thread(&ReplayEngine::audioLoop, this);
            } else {
                m_audioEncoder.reset();
                m_audioBuffer.reset();
                m_audioMixer.reset();
            }
        } else {
            DR_LOG_WARN("Audio encoder is unavailable: {}", audioError.toStdString());
            m_audioBuffer.reset();
        }
    }

    {
        std::lock_guard lock(m_mutex);
        m_stopRequested = false;
    }
    m_running.store(true, std::memory_order_relaxed);
    m_thread = std::thread(&ReplayEngine::workerLoop, this);

    DR_LOG_INFO("Replay engine started: {}x{} @ {} fps, {} s buffer, {} MiB limit, encoder {}",
                config.size.width(), config.size.height(), config.fps, config.bufferSeconds,
                config.memoryLimitBytes / (1024u * 1024u), m_encoderName.toStdString());
    return true;
}

void ReplayEngine::stop()
{
    if (m_microphoneCapture) {
        m_microphoneCapture->stop();
        m_microphoneCapture.reset();
    }
    if (m_audioCapture) {
        m_audioCapture->stop();
        m_audioCapture.reset();
    }
    m_audioStop.store(true, std::memory_order_relaxed);
    if (m_audioThread.joinable()) m_audioThread.join();
    m_audioMixer.reset();
    if (m_micEncoder) {
        QString micError;
        if (!m_micEncoder->finish(&micError)) DR_LOG_WARN("Microphone encoder flush failed: {}", micError.toStdString());
        m_micEncoder.reset();
    }
    m_micBuffer.reset();
    if (m_audioEncoder) {
        QString audioError;
        if (!m_audioEncoder->finish(&audioError)) {
            DR_LOG_WARN("Audio encoder flush failed: {}", audioError.toStdString());
        }
        m_audioEncoder.reset();
    }
    m_audioActive.store(false, std::memory_order_relaxed);

    {
        std::lock_guard lock(m_mutex);
        m_stopRequested = true;
    }
    m_cv.notify_all();

    if (m_thread.joinable()) {
        m_thread.join();
    }

    if (m_encoder) {
        // workerLoop owns encoder finalisation and closes it before join returns.
        m_encoder.reset();
    }

    m_audioBuffer.reset();

    if (m_running.exchange(false, std::memory_order_relaxed)) {
        DR_LOG_INFO("Replay engine stopped");
    }
}

std::unique_ptr<VideoEncoder> ReplayEngine::makeVideoEncoder(ID3D11Device* device, QString* error)
{
    VideoEncoderConfig c;
    c.size=m_config.size; c.fps=m_config.fps; c.bitrateKbps=m_config.bitrateKbps;
    c.maxBitrateKbps=m_config.maxBitrateKbps; c.quality=m_config.quality;
    c.rateControl=m_config.rateControl; c.gopSeconds=m_config.gopSeconds;
    c.preferredEncoder=m_config.preferredEncoder; c.d3dDevice=device;
    c.onPacket = [this](const AVPacket& packet) {
        if (!m_buffer) return;
        m_buffer->push(packet, m_clock.nsecsElapsed(), 1);
        m_buffer->trim(m_config.bufferSeconds, m_config.memoryLimitBytes);
    };
    return VideoEncoder::create(c, error);
}

bool ReplayEngine::gpuCandidate() const
{
    std::lock_guard lock(m_mutex);
    return m_running.load(std::memory_order_relaxed) && (m_gpuActive || (!m_gpuAttempted && m_encoderName == QStringLiteral("h264_nvenc")));
}

bool ReplayEngine::submitGpuFrame(ID3D11Device* device, ID3D11Texture2D* texture, QString* error)
{
    std::lock_guard lock(m_mutex);
    if (!m_running.load(std::memory_order_relaxed) || !device || !texture) return false;
    if (!m_gpuAttempted) {
        m_gpuAttempted = true;
        auto gpu = makeVideoEncoder(device, error);
        if (!gpu) return false;
        m_encoder = std::move(gpu);
        m_streamInfo = m_encoder->streamInfo();
        m_gpuDevice = device;
        m_gpuActive = true;
        DR_LOG_INFO("Replay GPU path enabled: D3D11 -> NVENC");
    }
    if (!m_gpuActive || m_gpuDevice.Get() != device) return false;
    m_latestGpu = texture;
    m_latestFrame = QImage();
    m_hasFrame = true;
    m_cv.notify_one();
    return true;
}

void ReplayEngine::submitFrame(const QImage& frame)
{
    if (!m_running.load(std::memory_order_relaxed) || frame.isNull()) {
        return;
    }

    std::lock_guard lock(m_mutex);
    m_gpuAttempted = true;
    m_latestGpu.Reset();
    m_latestFrame = frame;
    m_hasFrame = true;
    m_cv.notify_one();
}

void ReplayEngine::audioLoop()
{
    int64_t nextPts = 0;
    const int block = std::max(1, m_config.audioSampleRate / 100);
    VoiceProcessor voice(m_config.audioSampleRate, m_config.audioChannels, block, m_config.noiseSuppression, m_config.echoCancellation);
    if (!voice.ready(m_config.noiseSuppression, m_config.echoCancellation)) {
        DR_LOG_WARN("Voice processing initialization failed" );
    }
    while (!m_audioStop.load(std::memory_order_relaxed)) {
        const int64_t origin = m_videoOriginNs.load(std::memory_order_relaxed);
        if (origin >= 0) {
            // Allow independently scheduled WASAPI endpoints 100 ms to arrive.
            const int64_t horizon = static_cast<int64_t>(
                static_cast<double>(m_clock.nsecsElapsed() - origin - 100000000) * m_config.audioSampleRate / 1e9);
            while (nextPts + block <= horizon && !m_audioStop.load(std::memory_order_relaxed)) {
                auto tracks = m_audioMixer->readSeparate(nextPts, block);
                voice.process(tracks[0], tracks[1]);
                QString error;
                // Keep a system-only version for selective exports before mixing.
                if (m_micEncoder && !m_micEncoder->encode(tracks[0].data(), block, m_config.audioChannels,
                                                        m_config.audioSampleRate, nextPts, &error)) {
                    DR_LOG_WARN("Microphone encoding failed: {}", error.toStdString());
                    m_audioActive.store(false, std::memory_order_relaxed);
                    return;
                }
                for (size_t i = 0; i < tracks[0].size(); ++i)
                    tracks[0][i] = std::clamp(tracks[0][i] + tracks[1][i], -1.0f, 1.0f);
                if (!m_audioEncoder->encode(tracks[0].data(), block, m_config.audioChannels,
                                           m_config.audioSampleRate, nextPts, &error)) {
                    DR_LOG_WARN("Audio mix encoding failed: {}", error.toStdString());
                    m_audioActive.store(false, std::memory_order_relaxed);
                    return;
                }
                nextPts += block;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

bool ReplayEngine::microphoneActive() const
{
    return m_audioActive.load(std::memory_order_relaxed) && m_microphoneCapture
        && m_microphoneCapture->isRunning();
}

QString ReplayEngine::microphoneDeviceName() const
{
    return m_microphoneDeviceName;
}

void ReplayEngine::workerLoop()
{
    QImage current;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> currentGpu;
    int64_t frameIndex = 0;
    QString error;
    while (true) {
        bool switchToCpu = false;
        {
            std::unique_lock lock(m_mutex);
            if (m_stopRequested) break;
            if (current.isNull() && !currentGpu) {
                m_cv.wait_for(lock, std::chrono::milliseconds(100), [this] { return m_stopRequested || m_hasFrame; });
                if (m_stopRequested) break;
                if (!m_hasFrame) continue;
            } else {
                const qint64 deadlineMs = m_videoOriginNs.load(std::memory_order_relaxed) / 1000000 + frameIndex * 1000 / m_config.fps;
                const qint64 nowMs = m_clock.elapsed();
                if (deadlineMs > nowMs) m_cv.wait_for(lock, std::chrono::milliseconds(deadlineMs - nowMs), [this] { return m_stopRequested; });
                if (m_stopRequested) break;
            }
            if (m_hasFrame) {
                current = std::move(m_latestFrame);
                currentGpu = std::move(m_latestGpu);
                m_hasFrame = false;
                switchToCpu = m_gpuActive && !currentGpu && !current.isNull();
            }
        }
        if (switchToCpu) {
            QString ignored;
            m_encoder->finish(&ignored);
            auto replacement = makeVideoEncoder(nullptr, &error);
            if (!replacement) { DR_LOG_ERROR("CPU fallback failed: {}", error.toStdString()); break; }
            m_buffer->clear();
            {
                std::lock_guard lock(m_mutex);
                m_encoder = std::move(replacement); m_streamInfo = m_encoder->streamInfo();
                m_encoderName = m_encoder->encoderName(); m_gpuActive = false; m_gpuDevice.Reset();
            }
            DR_LOG_WARN("GPU path unavailable; replay buffer restarted using CPU frames");
        }
        if (frameIndex == 0) m_videoOriginNs.store(m_clock.nsecsElapsed(), std::memory_order_relaxed);
        const bool ok = currentGpu ? m_encoder->encodeTexture(currentGpu.Get(), frameIndex, &error)
                                   : m_encoder->encodeFrame(current.constBits(), current.bytesPerLine(), frameIndex, &error);
        if (!ok) {
            { std::lock_guard lock(m_mutex); m_lastError = error; }
            DR_LOG_ERROR("Replay encoding failed: {}", error.toStdString()); break;
        }
        ++frameIndex;
    }
    if (m_encoder) {
        QString flushError;
        if (!m_encoder->finish(&flushError)) {
            std::lock_guard lock(m_mutex);
            if (m_lastError.isEmpty()) m_lastError = flushError;
            DR_LOG_WARN("Replay encoder flush failed: {}", flushError.toStdString());
        }
    }
    m_running.store(false, std::memory_order_relaxed);
}

bool ReplayEngine::saveSnapshot(double seconds, const QString& path, QString* error)
{
    if (error != nullptr) {
        error->clear();
    }

    std::lock_guard exportLock(m_exportMutex);

    std::vector<ReplayPacketPtr> snapshot;
    VideoStreamInfo info;
    if (!createSnapshot(seconds, &snapshot, &info, error)) {
        return false;
    }
    return exportSnapshotToMp4(snapshot, info, path, error);
}

bool ReplayEngine::createSnapshot(double seconds, std::vector<ReplayPacketPtr>* packets,
                                  VideoStreamInfo* streamInfo, QString* error) const
{
    return createSnapshotWithAudio(seconds, packets, streamInfo, nullptr, nullptr, nullptr, error);
}

bool ReplayEngine::createSnapshotWithAudio(double seconds,
                                           std::vector<ReplayPacketPtr>* packets,
                                           VideoStreamInfo* streamInfo,
                                           std::vector<ReplayPacketPtr>* audioPackets,
                                           AudioStreamInfo* audioInfo, int64_t* audioStartPts,
                                           QString* error, std::vector<ReplayPacketPtr>* micPackets) const
{
    if (micPackets) micPackets->clear();
    if (error != nullptr) {
        error->clear();
    }
    if (audioPackets != nullptr) {
        audioPackets->clear();
    }
    if (audioInfo != nullptr) {
        *audioInfo = AudioStreamInfo{};
    }
    if (audioStartPts != nullptr) {
        *audioStartPts = 0;
    }
    if (m_buffer == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("The replay buffer is not running");
        }
        return false;
    }

    std::vector<ReplayPacketPtr> snapshot = m_buffer->snapshotLastSeconds(seconds);
    if (snapshot.empty()) {
        if (error != nullptr) {
            *error = QStringLiteral("The replay buffer does not contain a decodable snapshot");
        }
        return false;
    }

    if (streamInfo != nullptr) {
        std::lock_guard lock(m_mutex);
        *streamInfo = m_streamInfo;
    }

    if (audioPackets != nullptr && m_audioBuffer != nullptr) {
        // Encoded video PTS is the shared media timeline; delivery timestamps
        // include encoder latency and must not shift the audio cut.
        const int64_t audioCutoff = snapshot.front()->packet->pts * m_config.audioSampleRate / m_config.fps;
        *audioPackets = m_audioBuffer->snapshotFromPts(audioCutoff);
        if (micPackets && m_micBuffer) *micPackets = m_micBuffer->snapshotFromPts(audioCutoff);
        const auto* last = snapshot.back()->packet;
        const int64_t audioEnd = (last->pts + std::max<int64_t>(1, last->duration))
            * m_config.audioSampleRate / m_config.fps;
        std::erase_if(*audioPackets, [audioEnd](const ReplayPacketPtr& stored) {
            return stored->packet->pts + std::max<int64_t>(1, stored->packet->duration) > audioEnd;
        });
        if (micPackets) std::erase_if(*micPackets, [audioEnd](const ReplayPacketPtr& stored) {
            return stored->packet->pts + std::max<int64_t>(1, stored->packet->duration) > audioEnd;
        });
        const ReplayBufferStats audioStats = m_audioBuffer->stats();
        DR_LOG_INFO(
            "Audio snapshot: buffer has {} packet(s), {:.2f} s, {} callback(s); cutoff {} ticks, selected {}",
            audioStats.packetCount, audioStats.durationSeconds,
            m_audioCallbacks.load(std::memory_order_relaxed), audioCutoff, audioPackets->size());
        if (audioStartPts != nullptr) {
            *audioStartPts = audioCutoff;
        }
        if (audioInfo != nullptr) {
            std::lock_guard lock(m_mutex);
            *audioInfo = m_audioInfo;
        }
    }

    if (packets != nullptr) {
        *packets = std::move(snapshot);
    }
    return true;
}

QString ReplayEngine::audioDeviceName() const
{
    std::lock_guard lock(m_mutex);
    return m_audioDeviceName;
}

bool ReplayEngine::audioActive() const
{
    return m_audioActive.load(std::memory_order_relaxed) && m_audioCapture != nullptr
        && m_audioCapture->isRunning();
}

ReplayBufferStats ReplayEngine::stats() const
{
    if (m_buffer == nullptr) {
        return {};
    }
    return m_buffer->stats();
}

QString ReplayEngine::encoderName() const
{
    std::lock_guard lock(m_mutex);
    return m_encoderName;
}

QString ReplayEngine::lastError() const
{
    std::lock_guard lock(m_mutex);
    return m_lastError;
}

}  // namespace dr
