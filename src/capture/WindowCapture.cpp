#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <dwmapi.h>
#include <d3d11_4.h>
#include <future>
#include "capture/CaptureManager.hpp"
#include "capture/FramePacer.hpp"
#include "graphics/D3D11Context.hpp"
#include <QElapsedTimer>

namespace dr {
using namespace winrt::Windows::Graphics;
namespace Wgc = winrt::Windows::Graphics::Capture;
using namespace std::chrono_literals;

bool CaptureManager::startWindow(const AppWindow& target, bool cursor, QString* error, PrepareConsumer prepare)
{
    auto fail = [&](QString message) {
        if (error) *error = message;
        setState(CaptureState::Error, message);
        return false;
    };
    if (m_thread.joinable() || !target.valid()) return fail(tr("Select an open application window."));
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(MonitorFromWindow(target.handle, MONITOR_DEFAULTTONEAREST), &info))
        return fail(tr("Cannot locate the window's display."));
    MonitorInfo monitor;
    for (const auto& candidate : MonitorManager::enumerate())
        if (candidate.deviceName == QString::fromWCharArray(info.szDevice)) monitor = candidate;
    if (monitor.resolution.isEmpty()) return fail(tr("Cannot locate the window's display."));
    QString reason;
    auto device = D3D11Context::create(monitor, &reason);
    if (!device) return fail(reason);
    Microsoft::WRL::ComPtr<ID3D11Multithread> protection;
    if (SUCCEEDED(device->context()->QueryInterface(IID_PPV_ARGS(&protection))))
        protection->SetMultithreadProtected(TRUE);
    {
        std::lock_guard lock(m_mutex);
        m_state = CaptureState::Starting;
        m_lastError.clear();
        m_stats = {};
        m_monitorDescription = target.label();
    }
    emit stateChanged();
    m_stopRequested = false;
    // Create the WinRT objects on a dedicated MTA. Only the application
    // thread constructs the replay engine. Synchronize before the first frame.
    std::promise<QSize> ready;
    auto size = ready.get_future();
    std::promise<bool> consumer;
    auto* raw = device->device();
    Microsoft::WRL::ComPtr<ID3D11Device> keepAlive = raw;
    m_thread = std::thread([this, target, cursor, device = std::move(device),
                            ready = std::move(ready), start = consumer.get_future()]() mutable {
        // Keep normal priority. A below-normal thread can starve for seconds on a busy CPU.
        bool initialized = false, announced = false;
        QString failure;
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            initialized = true;
            if (!Wgc::GraphicsCaptureSession::IsSupported() || !target.valid())
                throw winrt::hresult_error(E_NOTIMPL);
            auto factory = winrt::get_activation_factory<Wgc::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
            Wgc::GraphicsCaptureItem item{nullptr};
            winrt::check_hresult(factory->CreateForWindow(target.handle, winrt::guid_of<Wgc::GraphicsCaptureItem>(),
                                                          winrt::put_abi(item)));
            winrt::com_ptr<IDXGIDevice> dxgi;
            winrt::check_hresult(device->device()->QueryInterface(IID_PPV_ARGS(dxgi.put())));
            winrt::com_ptr<IInspectable> wrapper;
            winrt::check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi.get(), wrapper.put()));
            const auto graphics = wrapper.as<winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice>();
            const auto format = winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized;
            auto size = item.Size();
            if (size.Width < 2 || size.Height < 2) throw winrt::hresult_error(E_INVALIDARG);
            auto pool = Wgc::Direct3D11CaptureFramePool::CreateFreeThreaded(graphics, format, 2, size);
            auto session = pool.CreateCaptureSession(item);
            if (auto options = session.try_as<Wgc::IGraphicsCaptureSession2>())
                options.IsCursorCaptureEnabled(cursor);
            auto signal = std::make_shared<winrt::handle>(CreateEventW(nullptr, FALSE, FALSE, nullptr));
            if (!*signal) winrt::throw_last_error();
            auto closed = std::make_shared<std::atomic_bool>(false);
            auto onClose = item.Closed(winrt::auto_revoke, [closed, signal](auto&&, auto&&) {
                closed->store(true);
                SetEvent(signal->get());
            });
            auto onFrame = pool.FrameArrived(winrt::auto_revoke, [signal](auto&&, auto&&) {
                SetEvent(signal->get());
            });
            session.StartCapture();
            ready.set_value({size.Width, size.Height});
            announced = true;
            if (start.get()) {
                setState(CaptureState::Running, {});
                CaptureStats stats{};
                QElapsedTimer timer;
                timer.start();
                quint64 previous = 0;
                FramePacer pacer;
                auto next = FramePacer::Clock::now();
                while (!m_stopRequested && !closed->load()) {
                    if (m_beforeAcquire) m_beforeAcquire();
                    if (WaitForSingleObject(signal->get(), 100) != WAIT_OBJECT_0) {
                        ++stats.timeouts;
                    } else {
                        if (closed->load() || m_stopRequested) break;
                        pacer.waitUntil(next);
                        auto frame = pool.TryGetNextFrame();
                        if (!frame) continue;
                        if (auto newer = pool.TryGetNextFrame()) frame = std::move(newer);
                        const auto actual = frame.ContentSize();
                        if (actual.Width < 2 || actual.Height < 2) continue;
                        if (actual.Width != size.Width || actual.Height != size.Height) {
                            frame.Close();
                            size = actual;
                            pool.Recreate(graphics, format, 2, size);
                            continue;
                        }
                        auto access = frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
                        CaptureFrame input;
                        winrt::check_hresult(access->GetInterface(IID_PPV_ARGS(&input.texture)));
                        input.device = device->device();
                        input.deviceContext = device->context();
                        input.hasNewImage = true;
                        input.captureTimeNs = std::chrono::duration_cast<std::chrono::nanoseconds>(
                            FramePacer::Clock::now().time_since_epoch()).count();
                        stats.frameSize = QSize(size.Width, size.Height);
                        ++stats.frames;
                        if (m_callback) m_callback(input);
                        const auto period = std::chrono::nanoseconds(1000000000LL / std::max(1, m_frameRateLimit.load()));
                        next = std::max(next + period, FramePacer::Clock::now());
                    }
                    if (timer.elapsed() >= 1000) {
                        stats.fps = 1000.0 * (stats.frames - previous) / timer.restart();
                        previous = stats.frames;
                        publishStats(stats);
                        if (!target.valid()) break;
                    }
                }
                publishStats(stats);
                if (!m_stopRequested) failure = tr("The selected window was closed. Recording stopped.");
            }
            onFrame.revoke();
            onClose.revoke();
            session.Close();
            pool.Close();
        } catch (const winrt::hresult_error& e) {
            failure = tr("Window capture unavailable (0x%1).").arg(unsigned(e.code().value), 8, 16, QChar('0'));
        } catch (...) {
            failure = tr("Window capture could not start.");
        }
        if (initialized) winrt::uninit_apartment();
        setState(failure.isEmpty() ? CaptureState::Stopped : CaptureState::Error, failure);
        if (!announced) ready.set_value({});
    });
    monitor.resolution = size.get();
    const bool ok = !monitor.resolution.isEmpty() && (!prepare || prepare(monitor, raw, &reason));
    consumer.set_value(ok);
    if (!ok) {
        stop();
        return fail(reason.isEmpty() ? lastError() : reason);
    }
    return true;
}
}
