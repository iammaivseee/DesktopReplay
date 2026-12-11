#include "audio/WasapiLoopback.hpp"

#include "diagnostics/Logger.hpp"

#include <QByteArray>

#include <windows.h>

#include <initguid.h>
#include <propkeydef.h>
#include <functiondiscoverykeys_devpkey.h>

#include <audioclient.h>
#include <combaseapi.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <propvarutil.h>

#include <algorithm>
#include <cstring>
#include <vector>

namespace dr {
namespace {

constexpr REFERENCE_TIME kRequestedBufferDuration = 10000000 / 10;  // 100 ms

QString hresultText(HRESULT hr)
{
    wchar_t* message = nullptr;
    const DWORD length = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM
            | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, static_cast<DWORD>(hr), MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<LPWSTR>(&message), 0, nullptr);
    QString result;
    if (length > 0 && message != nullptr) {
        result = QString::fromWCharArray(message, static_cast<int>(length)).trimmed();
        LocalFree(message);
    }
    if (result.isEmpty()) {
        result = QStringLiteral("HRESULT 0x%1").arg(static_cast<quint32>(hr), 8, 16, QLatin1Char('0'));
    }
    return result;
}

QString friendlyName(IMMDevice* device)
{
    IPropertyStore* store = nullptr;
    if (FAILED(device->OpenPropertyStore(STGM_READ, &store)) || store == nullptr) {
        return {};
    }
    PROPVARIANT value;
    PropVariantInit(&value);
    QString name;
    if (SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &value)) && value.vt == VT_LPWSTR) {
        name = QString::fromWCharArray(value.pwszVal);
    }
    PropVariantClear(&value);
    store->Release();
    return name;
}

}  // namespace

WasapiLoopback::WasapiLoopback() = default;

WasapiLoopback::~WasapiLoopback()
{
    stop();
}

bool WasapiLoopback::start(const AudioCaptureConfig& config, std::function<int64_t()> clockNs,
                           AudioDataCallback callback, QString* error)
{
    if (error != nullptr) {
        error->clear();
    }
    if (m_thread.joinable()) {
        if (error != nullptr) {
            *error = QStringLiteral("Audio capture is already running");
        }
        return false;
    }
    if (!callback || !clockNs) {
        if (error != nullptr) {
            *error = QStringLiteral("Audio capture callback is missing");
        }
        return false;
    }

    m_deviceId = config.deviceId;
    m_microphone = config.microphone;
    m_synthesizeSilence = config.synthesizeSilence;
    m_lastError.clear();
    m_deviceName.clear();
    m_clockNs = std::move(clockNs);
    m_callback = std::move(callback);
    m_stopRequested.store(false, std::memory_order_relaxed);
    m_startupDone.store(false, std::memory_order_relaxed);
    m_startupOk.store(false, std::memory_order_relaxed);

    m_running.store(true, std::memory_order_relaxed);
    m_thread = std::thread(&WasapiLoopback::threadMain, this);

    // Wait for the audio client to start (or fail) so start() can report a
    // useful error instead of returning a dead capture object.
    for (int attempt = 0; attempt < 500; ++attempt) {
        if (m_startupDone.load(std::memory_order_acquire)) {
            break;
        }
        Sleep(10);
    }

    if (!m_startupDone.load(std::memory_order_acquire)
        || !m_startupOk.load(std::memory_order_relaxed)) {
        m_stopRequested.store(true, std::memory_order_relaxed);
        if (m_thread.joinable()) {
            m_thread.join();
        }
        m_running.store(false, std::memory_order_relaxed);
        if (error != nullptr) {
            *error = m_lastError.isEmpty() ? QStringLiteral("Audio capture failed to start")
                                           : m_lastError;
        }
        return false;
    }
    return true;
}

void WasapiLoopback::stop()
{
    m_stopRequested.store(true, std::memory_order_relaxed);
    if (m_thread.joinable()) {
        m_thread.join();
    }
    m_running.store(false, std::memory_order_relaxed);
}

QString WasapiLoopback::deviceName() const
{
    return m_deviceName;
}

QString WasapiLoopback::lastError() const
{
    return m_lastError;
}

void WasapiLoopback::threadMain()
{
    struct StartGuard {
        std::atomic<bool>& done;
        ~StartGuard() { done.store(true, std::memory_order_release); }
    } startGuard{m_startupDone};

    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool comInitialised = SUCCEEDED(comResult);
    if (!comInitialised && comResult != RPC_E_CHANGED_MODE) {
        m_lastError = QStringLiteral("Cannot initialise COM for audio capture: %1")
                          .arg(hresultText(comResult));
        DR_LOG_WARN("WASAPI: {}", m_lastError.toStdString());
        m_running.store(false, std::memory_order_relaxed);
        return;
    }

    IMMDeviceEnumerator* enumerator = nullptr;
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                  __uuidof(IMMDeviceEnumerator),
                                  reinterpret_cast<void**>(&enumerator));
    if (FAILED(hr) || enumerator == nullptr) {
        m_lastError = QStringLiteral("Cannot create the audio device enumerator: %1")
                          .arg(hresultText(hr));
        DR_LOG_WARN("WASAPI: {}", m_lastError.toStdString());
        m_running.store(false, std::memory_order_relaxed);
        if (comInitialised) {
            CoUninitialize();
        }
        return;
    }

    IMMDevice* device = nullptr;
    if (!m_deviceId.isEmpty()) {
        hr = enumerator->GetDevice(reinterpret_cast<LPCWSTR>(m_deviceId.utf16()), &device);
    }
    if (m_deviceId.isEmpty()) {
        hr = enumerator->GetDefaultAudioEndpoint(m_microphone ? eCapture : eRender, eConsole, &device);
    }
    if (FAILED(hr) || device == nullptr) {
        m_lastError =
            QStringLiteral("Audio device is unavailable: %1").arg(hresultText(hr));
        DR_LOG_WARN("WASAPI: {}", m_lastError.toStdString());
        enumerator->Release();
        m_running.store(false, std::memory_order_relaxed);
        if (comInitialised) {
            CoUninitialize();
        }
        return;
    }

    {
        const QString name = friendlyName(device);
        if (!name.isEmpty()) {
            m_deviceName = name;
        }
    }

    IAudioClient* client = nullptr;
    hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                          reinterpret_cast<void**>(&client));
    if (FAILED(hr) || client == nullptr) {
        m_lastError =
            QStringLiteral("Cannot activate the audio client: %1").arg(hresultText(hr));
        DR_LOG_WARN("WASAPI: {}", m_lastError.toStdString());
        device->Release();
        enumerator->Release();
        m_running.store(false, std::memory_order_relaxed);
        if (comInitialised) {
            CoUninitialize();
        }
        return;
    }

    WAVEFORMATEX* mixFormat = nullptr;
    hr = client->GetMixFormat(&mixFormat);
    if (FAILED(hr) || mixFormat == nullptr) {
        m_lastError =
            QStringLiteral("Cannot read the audio mix format: %1").arg(hresultText(hr));
        DR_LOG_WARN("WASAPI: {}", m_lastError.toStdString());
        client->Release();
        device->Release();
        enumerator->Release();
        m_running.store(false, std::memory_order_relaxed);
        if (comInitialised) {
            CoUninitialize();
        }
        return;
    }

    const int channels = mixFormat->nChannels;
    const int sampleRate = static_cast<int>(mixFormat->nSamplesPerSec);
    static const GUID kIeeeFloatSubtype = {
        0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
    const bool isFloat = mixFormat->wFormatTag == WAVE_FORMAT_IEEE_FLOAT
        || (mixFormat->wFormatTag == WAVE_FORMAT_EXTENSIBLE
            && IsEqualGUID(reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(mixFormat)->SubFormat,
                           kIeeeFloatSubtype));
    const bool isPcm = mixFormat->wFormatTag == WAVE_FORMAT_PCM
        || (mixFormat->wFormatTag == WAVE_FORMAT_EXTENSIBLE
            && reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(mixFormat)->SubFormat.Data1 == WAVE_FORMAT_PCM);
    const int bits = mixFormat->wBitsPerSample;
    if ((!isFloat && !(isPcm && (bits == 16 || bits == 24 || bits == 32)))
        || (isFloat && bits != 32) || channels <= 0 || sampleRate <= 0) {
        m_lastError = QStringLiteral(
                          "Unsupported audio mix format: %1 Hz, %2 channel(s), format tag %3")
                          .arg(sampleRate)
                          .arg(channels)
                          .arg(mixFormat->wFormatTag);
        DR_LOG_WARN("WASAPI: {}", m_lastError.toStdString());
        CoTaskMemFree(mixFormat);
        client->Release();
        device->Release();
        enumerator->Release();
        m_running.store(false, std::memory_order_relaxed);
        if (comInitialised) {
            CoUninitialize();
        }
        return;
    }

    hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                            (m_microphone ? 0 : AUDCLNT_STREAMFLAGS_LOOPBACK) | AUDCLNT_STREAMFLAGS_NOPERSIST,
                            kRequestedBufferDuration, 0, mixFormat, nullptr);
    if (FAILED(hr)) {
        m_lastError =
            QStringLiteral("Cannot initialise audio capture: %1").arg(hresultText(hr));
        DR_LOG_WARN("WASAPI: {}", m_lastError.toStdString());
        CoTaskMemFree(mixFormat);
        client->Release();
        device->Release();
        enumerator->Release();
        m_running.store(false, std::memory_order_relaxed);
        if (comInitialised) {
            CoUninitialize();
        }
        return;
    }

    IAudioCaptureClient* capture = nullptr;
    hr = client->GetService(__uuidof(IAudioCaptureClient),
                            reinterpret_cast<void**>(&capture));
    if (FAILED(hr) || capture == nullptr) {
        m_lastError = QStringLiteral("Cannot get the audio capture service: %1")
                          .arg(hresultText(hr));
        DR_LOG_WARN("WASAPI: {}", m_lastError.toStdString());
        CoTaskMemFree(mixFormat);
        client->Release();
        device->Release();
        enumerator->Release();
        m_running.store(false, std::memory_order_relaxed);
        if (comInitialised) {
            CoUninitialize();
        }
        return;
    }

    hr = client->Start();
    if (FAILED(hr)) {
        m_lastError = QStringLiteral("Cannot start audio capture: %1").arg(hresultText(hr));
        DR_LOG_WARN("WASAPI: {}", m_lastError.toStdString());
        capture->Release();
        CoTaskMemFree(mixFormat);
        client->Release();
        device->Release();
        enumerator->Release();
        m_running.store(false, std::memory_order_relaxed);
        if (comInitialised) {
            CoUninitialize();
        }
        return;
    }

    DR_LOG_INFO("Audio capture started: {} ({} Hz, {} channel(s), shared capture)",
                m_deviceName.isEmpty() ? "default output" : m_deviceName.toStdString(), sampleRate,
                channels);

    m_startupOk.store(true, std::memory_order_relaxed);
    m_startupDone.store(true, std::memory_order_release);

    LARGE_INTEGER frequency{}, counter{};
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&counter);
    const int64_t clockOffset = m_clockNs() - static_cast<int64_t>(
        static_cast<double>(counter.QuadPart) * 1e9 / frequency.QuadPart);
    std::vector<float> silence;
    std::vector<float> converted;
    int64_t lastDeliveryNs = m_clockNs ? m_clockNs() : 0;
    bool loggedSilence = false;
    while (!m_stopRequested.load(std::memory_order_relaxed)) {
        Sleep(10);
        bool sawPacket = false;

        for (;;) {
            UINT32 packetFrames = 0;
            hr = capture->GetNextPacketSize(&packetFrames);
            if (FAILED(hr)) {
                DR_LOG_WARN("Audio device disconnected: {}", hresultText(hr).toStdString());
                m_stopRequested.store(true, std::memory_order_relaxed);
                break;
            }
            if (packetFrames == 0) {
                break;
            }
            sawPacket = true;

            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            UINT64 devicePosition = 0;
            UINT64 qpcPosition = 0;
            hr = capture->GetBuffer(&data, &frames, &flags, &devicePosition, &qpcPosition);
            if (FAILED(hr)) {
                DR_LOG_WARN("WASAPI: GetBuffer failed: {}", hresultText(hr).toStdString());
                m_stopRequested.store(true, std::memory_order_relaxed);
                break;
            }
            if (frames > 0) {
                const int64_t timeNs = (flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR) != 0
                    ? m_clockNs() - static_cast<int64_t>(frames) * 1000000000LL / sampleRate
                    : static_cast<int64_t>(qpcPosition) * 100 + clockOffset;
                if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || data == nullptr) {
                    silence.assign(static_cast<size_t>(frames) * channels, 0.0f);
                    m_callback(silence.data(), static_cast<int>(frames), channels, sampleRate,
                               timeNs);
                } else if (isFloat) {
                    m_callback(reinterpret_cast<const float*>(data), static_cast<int>(frames),
                               channels, sampleRate, timeNs);
                }
                if (isPcm && data != nullptr && (flags & AUDCLNT_BUFFERFLAGS_SILENT) == 0) {
                    converted.resize(static_cast<size_t>(frames) * channels);
                    for (size_t i = 0; i < converted.size(); ++i) {
                        int32_t value = 0;
                        if (bits == 16) { int16_t v; std::memcpy(&v, data + i * 2, 2); value = v; }
                        else if (bits == 24) {
                            const BYTE* b = data + i * 3;
                            value = int32_t(b[0]) | (int32_t(b[1]) << 8) | (int32_t(b[2]) << 16);
                            if (value & 0x800000) value |= ~0xffffff;
                        } else { std::memcpy(&value, data + i * 4, 4); }
                        converted[i] = static_cast<float>(value / (bits == 16 ? 32768.0 : bits == 24 ? 8388608.0 : 2147483648.0));
                    }
                    m_callback(converted.data(), static_cast<int>(frames), channels, sampleRate, timeNs);
                }
                lastDeliveryNs = timeNs;
            }
            capture->ReleaseBuffer(frames);
        }

        // A loopback endpoint produces nothing while the system is silent. Feed
        // silence into the encoder so the audio track stays continuous and the
        // clip still carries an AAC stream.
        if (m_synthesizeSilence && !sawPacket && !m_stopRequested.load()) {
            const int64_t nowNs = m_clockNs ? m_clockNs() : 0;
            const int64_t gapNs = nowNs - lastDeliveryNs;
            if (gapNs >= 30000000) {
                int64_t frames = gapNs * sampleRate / 1000000000LL;
                frames = std::min<int64_t>(frames, sampleRate / 5);  // at most 200 ms
                if (frames > 0) {
                    silence.assign(static_cast<size_t>(frames) * channels, 0.0f);
                    m_callback(silence.data(), static_cast<int>(frames), channels, sampleRate,
                               nowNs);
                    lastDeliveryNs = nowNs;
                    if (!loggedSilence) {
                        loggedSilence = true;
                        DR_LOG_INFO("WASAPI: no active render stream; injecting silence to keep the audio track continuous");
                    }
                }
            }
        }
    }

    client->Stop();
    capture->Release();
    CoTaskMemFree(mixFormat);
    client->Release();
    device->Release();
    enumerator->Release();
    m_running.store(false, std::memory_order_relaxed);
    if (comInitialised) {
        CoUninitialize();
    }
}

}  // namespace dr
