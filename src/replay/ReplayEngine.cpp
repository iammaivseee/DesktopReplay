#include "replay/ReplayEngine.hpp"
#include "audio/RecordingAudio.hpp"
#include "audio/VoiceProcessor.hpp"
#include "audio/MicrophoneGain.hpp"

#include "audio/RecoveringInput.hpp"
#include "audio/AudioMixer.hpp"
#include "diagnostics/Logger.hpp"
#include "replay/SnapshotExporter.hpp"

extern "C" {
#include <libavcodec/packet.h>
}

#include <d3d11_4.h>
#include <algorithm>
#include <cmath>
#include <chrono>
#include <utility>

namespace dr {

ReplayEngine::ReplayEngine(InputFactory factory) : m_inputFactory(std::move(factory)) {}

ReplayEngine::~ReplayEngine()
{
    stop();
}

bool ReplayEngine::start(const ReplayEngineConfig& config, QString* error, ID3D11Device* captureDevice)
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

    if (config.chatPid && (!config.systemAudioEnabled || !config.audioPid ||
        config.excludeAudioPid || config.chatPid == config.audioPid))
        return fail(QStringLiteral("Choose two different applications for game and chat"));
    m_config = config;
    m_marks.clear();
    m_budget = {};
    setBufferLimits(config.bufferSeconds, config.memoryLimitBytes);
    m_busyFrames = m_encodedFrames = m_superseded = 0;
    m_idle = false;
    m_throttleUntil = 0;
    m_busyStreak = 0;
    setMicrophoneVolume(config.microphoneVolume);
    setTalkKey(config.talkKey);
    m_talking = false;
    m_path = Unknown;
    m_freshFrames.store(0, std::memory_order_relaxed);
    m_encoderRestarts.store(0, std::memory_order_relaxed);
    m_micLevel.store(0.0f, std::memory_order_relaxed);
    m_microphoneDeviceName.clear();
    m_audioDeviceName.clear();
    m_buffer = std::make_unique<ReplayBuffer>(1, config.fps);
    m_lastError.clear();
    m_hasFrame = false;
    m_videoOriginNs.store(-1, std::memory_order_relaxed);
    m_audioCallbacks.store(0, std::memory_order_relaxed);

    m_gpuAttempted = false;
    m_gpuActive = false;
    m_latestGpu.reset(); m_gpuDevice.Reset();
    m_latestNv12.clear(); m_latestFrame = {};
    // The DXGI device already exists when CaptureManager prepares the consumer.
    // Avoid opening a host encoder just to discard it on the first frame.
    m_encoderName.clear();
    const auto preferred = config.encoderForCapture();
    const bool local = (config.captureVendorId == 0x10de && preferred.endsWith("_nvenc"))
        || (config.captureVendorId == 0x8086 && preferred.endsWith("_qsv"))
        || (config.captureVendorId == 0x1002 && preferred.endsWith("_amf"));
    if (captureDevice && local) {
        Microsoft::WRL::ComPtr<ID3D11Multithread> mt;
        Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
        captureDevice->GetImmediateContext(&context);
        if (context && SUCCEEDED(context.As(&mt))) {
            mt->SetMultithreadProtected(TRUE);
            m_encoderName = preferred;
            m_encoderName.replace(0, 4, config.codec);
            QString reason;
            m_encoder = makeVideoEncoder(captureDevice, &reason);
            if (m_encoder) {
                m_gpuDevice = captureDevice;
                m_gpuActive = m_gpuAttempted = true;
            } else {
                DR_LOG_WARN("Direct encoder unavailable at startup: {}", reason.toStdString());
            }
        }
    }
    if (!m_encoder) {
        m_encoder = makeVideoEncoder(nullptr, error);
        // Do not retry the same rejected device on frame one.
        m_gpuAttempted = m_encoder && !m_encoderName.isEmpty() && m_encoder->encoderName() == m_encoderName;
    }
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

        QString audioError;
        m_audioNextPts = 0;
        m_audioEncoder = makeAudioEncoder(*m_audioBuffer, &audioError);
        if (m_audioEncoder) {
            m_audioInfo = m_audioEncoder->streamInfo();
            m_audioMixer = std::make_unique<AudioMixer>(config.audioSampleRate, config.audioChannels);
            auto startInput = [this, &audioError](bool microphone, bool chat = false) {
                auto& capture = chat ? m_chatCapture : microphone ? m_microphoneCapture : m_audioCapture;
                auto input = m_inputFactory ? m_inputFactory() : std::make_unique<WasapiLoopback>();
                if (!input) return;
                capture = std::make_unique<RecoveringInput>(std::move(input));
                AudioCaptureConfig inputConfig;
                inputConfig.deviceId = microphone ? m_config.microphoneDeviceId : m_config.audioDeviceId;
                inputConfig.microphone = microphone;
                if (!microphone) {
                    inputConfig.expectedPath = chat ? m_config.chatPath : m_config.audioPath;
                    inputConfig.processId = chat ? m_config.chatPid : m_config.audioPid;
                    inputConfig.excludeProcess = m_config.excludeAudioPid;
                    inputConfig.processName = chat ? m_config.chatProcessName : m_config.audioProcessName;
                }
                inputConfig.synthesizeSilence = false;
                auto callback = [this, microphone, chat](const float* samples, int frames, int channels,
                                                   int rate, int64_t captureTimeNs) {
                    m_audioCallbacks.fetch_add(1, std::memory_order_relaxed);
                    const int64_t origin = m_videoOriginNs.load(std::memory_order_relaxed);
                    if (origin < 0) return;
                    const int64_t pts = static_cast<int64_t>(
                        static_cast<double>(captureTimeNs - origin) * m_config.audioSampleRate / 1e9);
                    float gain = std::clamp(chat ? m_config.chatVolume : m_config.audioVolume, 0, 100) / 100.0f;
                    if (microphone) {
                        // Gate at input time, before the mixer's delayed read.
                        const auto key = m_talkKey.load(std::memory_order_relaxed);
                        const bool open = !key || (GetAsyncKeyState(int(key)) & 0x8000);
                        m_talking.store(open, std::memory_order_relaxed);
                        gain = open ? 1.0f : 0.0f;
                    }
                    if (!m_audioMixer->push(chat ? 2 : microphone ? 1 : 0, samples, frames, channels, rate, pts, gain))
                        DR_LOG_WARN("Could not resample audio input");
                };
                if (!capture->start(inputConfig, [this] { return m_clock.nsecsElapsed(); },
                                    callback, &audioError)) {
                    DR_LOG_WARN("{} capture unavailable: {}", microphone ? "Microphone" : "System audio",
                                audioError.toStdString());
                    if (microphone) m_microphoneDeviceName = audioError;
                    else if (!chat) m_audioDeviceName = audioError;
                    if (inputConfig.processId) capture.reset();
                } else {
                    if (microphone) m_microphoneDeviceName = capture->deviceName();
                    else if (!chat) m_audioDeviceName = capture->deviceName();
                }
            };
            if (config.systemAudioEnabled) startInput(false);
            if (config.audioPid && config.systemAudioEnabled && !m_audioCapture) {
                if (error) *error = audioError;
                stop();
                m_buffer.reset();
                return false;
            }
            if (config.microphoneEnabled) startInput(true);
            if (config.chatPid) {
                startInput(false, true);
                m_chatBuffer = std::make_unique<ReplayBuffer>(1, config.audioSampleRate, false);
                if (!config.mergeAudio) m_chatEncoder = makeAudioEncoder(*m_chatBuffer, &audioError);
                if (!m_chatCapture || (!config.mergeAudio && !m_chatEncoder)) {
                    if (error) *error = audioError;
                    stop();
                    m_buffer.reset();
                    return false;
                }
            }
            // The video thread trims these buffers concurrently. Their addresses
            // stay stable when we change the AAC layout without reopening WASAPI.
            if (m_audioCapture && m_microphoneCapture)
                m_micOnlyBuffer = std::make_unique<ReplayBuffer>(1, config.audioSampleRate, false);
            if (!config.mergeAudio && m_micOnlyBuffer) {
                m_micOnlyEncoder = makeAudioEncoder(*m_micOnlyBuffer, &audioError);
                if (!m_micOnlyEncoder) {
                    if (error) *error = audioError;
                    stop();
                    m_buffer.reset();
                    return false;
                }
            }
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
            if (config.systemAudioEnabled && config.audioPid) {
                if (error) *error = audioError;
                stop();
                m_buffer.reset();
                return false;
            }
            m_audioBuffer.reset();
        }
    }

    {
        std::lock_guard lock(m_mutex);
        m_stopRequested = false;
        m_forcedKeyPts = -1;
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
    m_audioStop.store(true, std::memory_order_relaxed);
    {
        std::lock_guard lock(m_mutex);
        m_stopRequested = true;
    }
    m_cv.notify_all();
    // Video packet callbacks also trim the audio rings. Join before freeing them.
    if (m_thread.joinable()) m_thread.join();
    m_gpuLoad.stop();
    if (m_audioThread.joinable()) m_audioThread.join();
    m_chatCapture.reset();
    if (m_chatEncoder) {
        QString error;
        if (!m_chatEncoder->finish(&error)) DR_LOG_WARN("Chat flush failed: {}", error.toStdString());
        m_chatEncoder.reset();
    }
    m_chatBuffer.reset();
    if (m_microphoneCapture) {
        m_microphoneCapture->stop();
        m_microphoneCapture.reset();
    }
    if (m_audioCapture) {
        m_audioCapture->stop();
        m_audioCapture.reset();
    }
    m_audioMixer.reset();
    if (m_micOnlyEncoder) {
        QString micError;
        if (!m_micOnlyEncoder->finish(&micError)) DR_LOG_WARN("Microphone encoder flush failed: {}", micError.toStdString());
        m_micOnlyEncoder.reset();
    }
    m_micOnlyBuffer.reset();
    if (m_audioEncoder) {
        QString audioError;
        if (!m_audioEncoder->finish(&audioError)) {
            DR_LOG_WARN("Audio encoder flush failed: {}", audioError.toStdString());
        }
        m_audioEncoder.reset();
    }
    m_audioActive.store(false, std::memory_order_relaxed);
    m_latestGpu.reset();
    m_gpuDevice.Reset();
    m_latestFrame = {};
    m_latestNv12.clear();
    m_hasFrame = false;
    if (m_encoder) {
        // workerLoop owns encoder finalisation and closes it before join returns.
        m_encoder.reset();
    }

    m_audioBuffer.reset();
    m_buffer.reset();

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
    c.preferredEncoder = device ? m_encoderName : m_config.encoderForCapture();
    if (!device && m_config.codec != "h264") {
        if (c.preferredEncoder.isEmpty()) c.preferredEncoder = QStringLiteral("h264_nvenc");
        if (c.preferredEncoder == "libx264") {
            if (error) *error = QStringLiteral("HEVC and AV1 require a hardware encoder");
            return {};
        }
        c.preferredEncoder.replace(0, 4, m_config.codec);
    }
    c.d3dDevice = device;
    c.economy = m_config.profile == PerformanceProfile::Economy;
    c.onPacket = [this](const AVPacket& packet) {
        if (!m_buffer) return;
        m_buffer->push(packet, m_clock.nsecsElapsed(), 1);
        m_buffer->trimWithAudio(m_duration.load(), m_limitBytes.load(),
                                m_audioBuffer.get(), m_micOnlyBuffer.get(), m_chatBuffer.get());
    };
    auto encoder = VideoEncoder::create(c, error);
    if (!encoder && !device && m_config.preferredEncoder.isEmpty() && m_config.codec != "h264") {
        // Auto may need another GPU for AV1 even if the display adapter supports H.264.
        const auto first = c.preferredEncoder;
        for (const auto* suffix : {"_nvenc", "_qsv", "_amf"}) {
            c.preferredEncoder = m_config.codec + QString::fromLatin1(suffix);
            if (c.preferredEncoder == first) continue;
            encoder = VideoEncoder::create(c, error);
            if (encoder) break;
        }
    }
    return encoder;
}

void ReplayEngine::setBufferLimits(double seconds, size_t bytes)
{
    m_duration.store(seconds);
    m_limitBytes.store(m_budget.configure(bytes));
}

void ReplayEngine::updateAvailableMemory(size_t availableMiB, size_t totalMiB)
{
    if (!m_buffer) return;
    m_limitBytes.store(m_budget.sample(availableMiB, totalMiB, stats().memoryBytes));
    // The next video packet enforces both limits on the worker, even in idle.
}

void ReplayEngine::monitorAdapter(LUID adapter)
{
    if (m_config.profile == PerformanceProfile::Adaptive) m_gpuLoad.start(adapter);
}

void ReplayEngine::failCapture(const QString& reason)
{
    {
        std::lock_guard lock(m_mutex);
        if (m_stopRequested) return;
        m_lastError = reason;
        m_stopRequested = true;
    }
    DR_LOG_ERROR("Replay capture stopped: {}", reason.toStdString());
    m_cv.notify_all();
}

void ReplayEngine::reportCapturePressure(bool busy)
{
    if (!busy) { m_busyStreak = 0; return; }
    ++m_busyFrames;
    if (++m_busyStreak >= 3) {
        m_throttleUntil.store(m_clock.nsecsElapsed() + 1500000000LL, std::memory_order_relaxed);
        m_busyStreak = 0;
    }
}

bool ReplayEngine::gpuCandidate() const
{
    std::lock_guard lock(m_mutex);
    return m_running.load(std::memory_order_relaxed) && (m_gpuActive || (!m_gpuAttempted && (m_encoderName.endsWith("_nvenc") || m_encoderName.endsWith("_qsv") || m_encoderName.endsWith("_amf"))));
}

bool ReplayEngine::acceptsNv12() const
{
    std::lock_guard lock(m_mutex);
    return !m_gpuActive && m_encoder && m_encoder->pixelFormatName() == QStringLiteral("nv12");
}

void ReplayEngine::submitNv12(QByteArray pixels)
{
    if (!isRunning() || pixels.isEmpty()) return;
    std::lock_guard lock(m_mutex);
    m_gpuAttempted = true;
    m_latestFrame = {};
    m_latestGpu.reset();
    m_latestNv12 = std::move(pixels);
    if (m_hasFrame) ++m_superseded;
    m_hasFrame = true;
    m_cv.notify_one();
}

bool ReplayEngine::submitGpuFrame(ID3D11Device* device, std::shared_ptr<ID3D11Texture2D> texture, QString* error)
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
        DR_LOG_INFO("Replay GPU path enabled: D3D11 -> {}", m_encoderName.toStdString());
    }
    if (!m_gpuActive || m_gpuDevice.Get() != device) return false;
    m_latestGpu = std::move(texture);
    m_latestNv12.clear();
    m_latestFrame = QImage();
    if (m_hasFrame) ++m_superseded;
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
    m_latestGpu.reset();
    m_latestNv12.clear();
    m_latestFrame = frame;
    if (m_hasFrame) ++m_superseded;
    m_hasFrame = true;
    m_cv.notify_one();
}

std::unique_ptr<AudioEncoder> ReplayEngine::makeAudioEncoder(ReplayBuffer& ring, QString* error)
{
    AudioEncoderConfig config;
    config.sampleRate = m_config.audioSampleRate;
    config.channels = m_config.audioChannels;
    config.bitrateKbps = m_config.audioBitrateKbps;
    config.onPacket = [this, &ring](const AVPacket& packet) {
        ring.push(packet, m_clock.nsecsElapsed(), 1);
        ring.trim(m_duration.load(), size_t{64} * 1024u * 1024u);
    };
    return AudioEncoder::create(config,error);
}

bool ReplayEngine::setMergeAudio(bool merge)
{
    if (m_config.mergeAudio == merge) return true;
    if ((m_config.microphoneEnabled && !microphoneActive())
        || (m_config.systemAudioEnabled && !audioActive())) return false;
    if (!m_micOnlyBuffer && !m_chatBuffer) {
        // With a single source the recording already has one AAC track.
        m_config.mergeAudio = merge;
        return true;
    }
    // Prepare everything first. A failed allocation must leave the live route intact.
    QString error;
    auto primary = makeAudioEncoder(*m_audioBuffer,&error);
    auto voice = merge || !m_micOnlyBuffer ? nullptr : makeAudioEncoder(*m_micOnlyBuffer,&error);
    auto chat = merge || !m_chatBuffer ? nullptr : makeAudioEncoder(*m_chatBuffer,&error);
    if (!primary || (!merge && ((m_micOnlyBuffer && !voice) || (m_chatBuffer && !chat)))) {
        DR_LOG_WARN("Cannot change audio layout: {}", error.toStdString());
        return false;
    }
    std::lock_guard exportLock(m_exportMutex);
    m_audioStop.store(true);
    if (m_audioThread.joinable()) m_audioThread.join();
    // Closing an encoder may flush delayed AAC frames. Discard these before
    // relabelling the primary stream so voice cannot leak into system-only saves.
    m_audioEncoder.reset();
    m_micOnlyEncoder.reset();
    m_audioBuffer->clear();
    if (m_micOnlyBuffer) m_micOnlyBuffer->clear();
    m_chatEncoder.reset();
    if (m_chatBuffer) m_chatBuffer->clear();
    m_chatEncoder = std::move(chat);
    {
        std::lock_guard lock(m_mutex);
        // Request a new seek point on the video thread, including during idle
        // pacing. Do not retain delayed hardware packets from the old timeline.
        const auto origin = m_videoOriginNs.load(std::memory_order_relaxed);
        const auto elapsed = origin < 0 ? 0 : m_clock.nsecsElapsed() - origin;
        m_forcedKeyPts = (elapsed * m_config.fps + 999999999LL) / 1000000000LL;
        m_buffer->clear(m_forcedKeyPts);
    }
    m_cv.notify_one();
    m_audioEncoder = std::move(primary);
    m_micOnlyEncoder = std::move(voice);
    m_audioInfo = m_audioEncoder->streamInfo();
    m_config.mergeAudio = merge;
    m_audioStop.store(false);
    m_audioThread = std::thread(&ReplayEngine::audioLoop,this);
    DR_LOG_INFO("Audio layout changed in place: merged={}, samples={}",merge,m_config.audioSampleRate);
    return true;
}

void ReplayEngine::audioLoop()
{
    auto& nextPts = m_audioNextPts;
    const int block = std::max(1, m_config.audioSampleRate / 100);
    const bool denoise = m_microphoneCapture && m_config.noiseSuppression;
    const bool echo = m_microphoneCapture && m_audioCapture && m_config.echoCancellation;
    VoiceProcessor voice(m_config.audioSampleRate, m_config.audioChannels, block, denoise, echo);
    if (!voice.ready(denoise, echo)) {
        DR_LOG_WARN("Voice processing initialization failed" );
    }
    AudioMixer::Tracks tracks;
    while (!m_audioStop.load(std::memory_order_relaxed)) {
        const int64_t origin = m_videoOriginNs.load(std::memory_order_relaxed);
        if (origin >= 0) {
            // Allow independently scheduled WASAPI endpoints 100 ms to arrive.
            const int64_t horizon = static_cast<int64_t>(
                static_cast<double>(m_clock.nsecsElapsed() - origin - 100000000) * m_config.audioSampleRate / 1e9);
            // The mixer retains at most two seconds per source. After sleep or
            // a long scheduling stall, catch up only the newest 200 ms.
            if (horizon - nextPts > 2LL * m_config.audioSampleRate) {
                nextPts = (horizon / block - 20) * block;
                QString error;
                if (!m_audioEncoder->resumeAt(nextPts, &error)
                    || (m_chatEncoder && !m_chatEncoder->resumeAt(nextPts, &error))
                    || (m_micOnlyEncoder && !m_micOnlyEncoder->resumeAt(nextPts, &error))) {
                    DR_LOG_WARN("Cannot resume audio: {}", error.toStdString());
                    m_audioActive.store(false, std::memory_order_relaxed);
                    return;
                }
            }
            while (nextPts + block <= horizon && !m_audioStop.load(std::memory_order_relaxed)) {
                m_audioMixer->readSeparate(nextPts, block, tracks);
                voice.process(tracks[0], tracks[1]);
                QString error;
                if (m_chatCapture) {
                    if (tracks[2].empty()) tracks[2].assign(size_t(block) * m_config.audioChannels, 0.f);
                    auto measure = [](const auto& samples, std::atomic<float>& meter) {
                        float peak = 0;
                        for (float v : samples) peak = std::max(peak, std::abs(v));
                        auto previous = meter.load(std::memory_order_relaxed);
                        while (peak > previous && !meter.compare_exchange_weak(previous, peak, std::memory_order_relaxed)) {}
                    };
                    measure(tracks[0], m_gameLevel);
                    measure(tracks[2], m_chatLevel);
                    if (m_chatEncoder) {
                        if (!m_chatEncoder->encode(tracks[2].data(), block, m_config.audioChannels,
                                                  m_config.audioSampleRate, nextPts, &error)) {
                            DR_LOG_WARN("Chat encoding failed: {}", error.toStdString());
                            m_audioActive.store(false);
                            return;
                        }
                    } else {
                        for (size_t i = 0; i < tracks[0].size(); ++i)
                            tracks[0][i] = std::clamp(tracks[0][i] + tracks[2][i], -1.f, 1.f);
                    }
                }
                float peak = 0;
                if (!encodeRecordingAudio(tracks, bool(m_microphoneCapture), m_microphoneVolume.load(),
                                          block, m_config.audioChannels, m_config.audioSampleRate, nextPts,
                                          *m_audioEncoder, m_micOnlyEncoder.get(), peak, &error)) {
                    DR_LOG_WARN("Audio encoding failed: {}", error.toStdString());
                    m_audioActive.store(false, std::memory_order_relaxed);
                    return;
                }
                float previous = m_micLevel.load(std::memory_order_relaxed);
                while (peak > previous && !m_micLevel.compare_exchange_weak(previous, peak, std::memory_order_relaxed)) {}
                nextPts += block;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

void ReplayEngine::pollAudioInputs()
{
    if (!m_audioActive.load(std::memory_order_relaxed)) return;
    const auto now = m_clock.elapsed();
    if (m_audioCapture && m_audioCapture->poll(now)) {
        m_audioDeviceName = m_audioCapture->deviceName();
        DR_LOG_INFO("System audio reconnected without restarting the replay buffer");
    }
    if (m_microphoneCapture && m_microphoneCapture->poll(now)) {
        m_microphoneDeviceName = m_microphoneCapture->deviceName();
        DR_LOG_INFO("Microphone reconnected without restarting the replay buffer");
    }
    if (!microphoneActive()) m_talking.store(false, std::memory_order_relaxed);
}

bool ReplayEngine::markMoment()
{
    if (!isRunning() || !m_buffer) return false;
    const auto stats = m_buffer->stats();
    if (!stats.packetCount) return false;
    std::erase_if(m_marks, [&](auto pts) { return pts < stats.firstPts; });
    if (m_marks.size() == 512) m_marks.erase(m_marks.begin());
    if (m_marks.empty() || stats.lastPts > m_marks.back()) m_marks.push_back(stats.lastPts);
    return true;
}

std::vector<int> ReplayEngine::markersFor(const std::vector<ReplayPacketPtr>& packets) const
{
    std::vector<int> result;
    if (packets.empty()) return result;
    const auto first = packets.front()->packet->pts, last = packets.back()->packet->pts;
    for (auto pts : m_marks)
        if (pts >= first && pts <= last)
            result.push_back(int(((pts-first)*1000 + m_config.fps-1) / m_config.fps));
    return result;
}

bool ReplayEngine::chatActive() const
{
    return m_audioActive.load() && m_chatCapture && m_chatCapture->isRunning();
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
    // Keep normal priority. A below-normal thread can starve for seconds on a busy CPU.
    QImage current;
    std::shared_ptr<ID3D11Texture2D> currentGpu;
    QByteArray nv12;
    int64_t frameIndex = 0;
    int64_t lastFresh = 0;
    int slowFrames = 0;
    TickStride pacing;
    const int fps = m_config.fps;
    const int idleFps = m_config.profile == PerformanceProfile::Economy ? 5 : 10;
    QString error;
    while (true) {
        bool switchToCpu = false;
        int64_t forceKeyPts = -1;
        bool fresh = false;
        bool idle = false;
        {
            std::unique_lock lock(m_mutex);
            if (m_stopRequested) break;
            if (frameIndex == 0) {
                m_cv.wait_for(lock, std::chrono::milliseconds(100), [this] { return m_stopRequested || m_hasFrame; });
                if (m_stopRequested) break;
                if (!m_hasFrame) continue;
            } else {
                // Wake on a fresh frame, allowing half a frame for capture jitter.
                // A fixed timeout alone can repeatedly miss a frame by a few
                // microseconds and then overwrite it before the next deadline.
                idle = frameIndex - lastFresh > fps / 4;
                const int stride = pacing.next(fps, captureFps());
                const int64_t earliest = frameIndex + stride - 1;
                const bool still = frameIndex - lastFresh > 3LL * fps;
                // At 45 fps alternate 22 and 23 ticks for two still images per second.
                const int idleStep = still ? (fps + (fps % 2 && (frameIndex - 1) % fps < fps / 2)) / 2
                                           : (fps + idleFps / 2) / idleFps;
                const int64_t target = idle ? frameIndex + std::max(1, idleStep) - 1 : earliest;
                const auto origin = m_videoOriginNs.load(std::memory_order_relaxed);
                const auto half = 500000000LL / fps;
                const auto remaining = origin + target * 1000000000LL / fps + half - m_clock.nsecsElapsed();
                if (!m_hasFrame && remaining > 0) {
                    m_cv.wait_for(lock, std::chrono::nanoseconds(remaining),
                                  [this] { return m_stopRequested || m_hasFrame || m_forcedKeyPts >= 0; });
                }
                const auto early = origin + earliest * 1000000000LL / fps - half - m_clock.nsecsElapsed();
                if (!m_stopRequested && early > 0)
                    m_cv.wait_for(lock, std::chrono::nanoseconds(early), [this] { return m_stopRequested; });
                frameIndex = (m_hasFrame || m_forcedKeyPts >= 0) ? earliest : target;
                if (m_stopRequested) break;
            }
            forceKeyPts = std::exchange(m_forcedKeyPts, -1);
            if (m_hasFrame) {
                fresh = true;
                nv12 = std::move(m_latestNv12);
                current = std::move(m_latestFrame);
                currentGpu = std::move(m_latestGpu);
                m_hasFrame = false;
                switchToCpu = m_gpuActive && !currentGpu && (!current.isNull() || !nv12.isEmpty());
            }
        }
        if (switchToCpu) {
            QString ignored;
            m_encoder->finish(&ignored);
            auto replacement = makeVideoEncoder(nullptr, &error);
            if (!replacement) { DR_LOG_ERROR("CPU fallback failed: {}", error.toStdString()); break; }
            m_encoderRestarts.fetch_add(1, std::memory_order_relaxed);
            m_buffer->clear();
            {
                std::lock_guard lock(m_mutex);
                m_encoder = std::move(replacement); m_streamInfo = m_encoder->streamInfo();
                m_encoderName = m_encoder->encoderName(); m_gpuActive = false; m_gpuDevice.Reset();
            }
            DR_LOG_WARN("GPU path unavailable; replay buffer restarted using CPU frames");
        }
        if (frameIndex == 0) m_videoOriginNs.store(m_clock.nsecsElapsed(), std::memory_order_relaxed);
        // Skip missed deadlines after a stall. Bursts of duplicate encodes
        // compete with the game and would fall further behind in overload.
        const auto elapsed = m_clock.nsecsElapsed() - m_videoOriginNs.load(std::memory_order_relaxed);
        const int64_t due = elapsed / 1000000000 * m_config.fps
            + (elapsed % 1000000000) * m_config.fps / 1000000000;
        if (due > frameIndex + 1 || (idle && fresh && due > frameIndex)) frameIndex = due;
        if (forceKeyPts >= 0) {
            frameIndex = std::max(frameIndex, forceKeyPts);
            m_encoder->requestKeyframe();
        }
        if (fresh) lastFresh = frameIndex;
        m_idle.store(idle && !fresh, std::memory_order_relaxed);
        const auto started = m_clock.nsecsElapsed();
        bool ok;
        if (currentGpu) ok = m_encoder->encodeTexture(currentGpu, frameIndex, &error);
        else if (!fresh) ok = m_encoder->repeatFrame(frameIndex, &error);
        else if (!nv12.isEmpty()) ok = m_encoder->encodeNv12(nv12, frameIndex, &error);
        else ok = m_encoder->encodeFrame(current.constBits(), current.bytesPerLine(), frameIndex, &error);
        current = {};
        nv12.clear();
        if (!ok) {
            { std::lock_guard lock(m_mutex); m_lastError = error; }
            DR_LOG_ERROR("Replay encoding failed: {}", error.toStdString()); break;
        }
        // A single slow keyframe should not throttle the entire session.
        const auto finished = m_clock.nsecsElapsed();
        if (fresh && finished - started > 1000000000LL / fps) {
            if (++slowFrames >= 3) {
                m_throttleUntil.store(finished + 1500000000LL, std::memory_order_relaxed);
                slowFrames = 0;
            }
        } else slowFrames = 0;
        ++m_encodedFrames;
        if (fresh) m_freshFrames.fetch_add(1, std::memory_order_relaxed);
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
    std::vector<ReplayPacketPtr> audio, mic, chat;
    AudioStreamInfo audioInfo;
    int64_t start = 0;
    if (!createSnapshotWithAudio(seconds, &snapshot, &info, &audio, &audioInfo, &start, error, &mic, &chat))
        return false;
    return exportSnapshot(snapshot, info, audio, audioInfo, start, path, "mp4", error, mic, chat);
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
                                           QString* error, std::vector<ReplayPacketPtr>* micPackets,
                                           std::vector<ReplayPacketPtr>* chatPackets) const
{
    if (micPackets) micPackets->clear();
    if (chatPackets) chatPackets->clear();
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

    const auto origin = m_videoOriginNs.load(std::memory_order_relaxed);
    const bool still = origin >= 0 && m_idle.load(std::memory_order_relaxed);
    const auto end = still ? (m_clock.nsecsElapsed() - origin) * m_config.fps / 1000000000LL : 0;
    auto snapshot = m_buffer->snapshotLastSeconds(seconds, end, still ? 2 * m_config.fps : 0);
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
        if (chatPackets && m_chatBuffer) *chatPackets = m_chatBuffer->snapshotFromPts(audioCutoff);
        if (micPackets && m_micOnlyBuffer) *micPackets = m_micOnlyBuffer->snapshotFromPts(audioCutoff);
        const auto* last = snapshot.back()->packet;
        const int64_t audioEnd = (last->pts + std::max<int64_t>(1, last->duration))
            * m_config.audioSampleRate / m_config.fps;
        std::erase_if(*audioPackets, [audioEnd](const ReplayPacketPtr& stored) {
            return stored->packet->pts + std::max<int64_t>(1, stored->packet->duration) > audioEnd;
        });
        for (auto* secondary : {micPackets, chatPackets}) if (secondary) std::erase_if(*secondary, [audioEnd](const ReplayPacketPtr& stored) {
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
            audioInfo->microphoneOnly = m_microphoneCapture && !m_audioCapture;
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
    auto result = m_buffer->stats();
    if (m_audioBuffer) result.memoryBytes += m_audioBuffer->stats().memoryBytes;
    if (m_chatBuffer) result.memoryBytes += m_chatBuffer->stats().memoryBytes;
    if (m_micOnlyBuffer) result.memoryBytes += m_micOnlyBuffer->stats().memoryBytes;
    return result;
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
