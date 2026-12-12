#include "capture/DxgiCapture.hpp"
#include "graphics/GpuFrameComposer.hpp"
#include "replay/ReplayEngine.hpp"
#include "diagnostics/Logger.hpp"
#include <QCoreApplication>
#include <QThread>
#include <dxgi1_2.h>
#include <cstdio>
using Microsoft::WRL::ComPtr;
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    dr::logging::initialize();
    ComPtr<IDXGIFactory1> factory; if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return 1;
    ComPtr<ID3D11Device> device; ComPtr<ID3D11DeviceContext> context;
    for (UINT i=0;;++i) {
        ComPtr<IDXGIAdapter1> adapter; if (factory->EnumAdapters1(i,&adapter)==DXGI_ERROR_NOT_FOUND) break;
        DXGI_ADAPTER_DESC1 desc{}; adapter->GetDesc1(&desc); if (desc.VendorId!=0x10de) continue;
        if (SUCCEEDED(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                        nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context))) break;
    }
    if (!device) { std::puts("No NVIDIA device"); return 2; }
    D3D11_TEXTURE2D_DESC d{}; d.Width=640; d.Height=360; d.MipLevels=1; d.ArraySize=1;
    d.Format=DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count=1; d.Usage=D3D11_USAGE_DEFAULT;
    d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
    dr::CaptureFrame frame; frame.device=device; frame.deviceContext=context; frame.hasNewImage=true;
    if (FAILED(device->CreateTexture2D(&d,nullptr,&frame.texture))) return 3;
    ComPtr<ID3D11RenderTargetView> view; if (FAILED(device->CreateRenderTargetView(frame.texture.Get(),nullptr,&view))) return 4;
    const float color[]={1,0,0,1}; context->ClearRenderTargetView(view.Get(),color);
    frame.cursorVisible=true; frame.cursorPosition={80,80}; frame.cursorImage=QImage(24,24,QImage::Format_ARGB32); frame.cursorImage.fill(Qt::white);
    dr::GpuFrameComposer composer; QString error;
    auto texture=composer.compose(frame,QSize(640,360),true,&error);
    if (!texture) { std::printf("Compose failed: %s\n",qPrintable(error)); return 5; }
    dr::ReplayEngine engine; dr::ReplayEngineConfig config; config.size=QSize(640,360); config.fps=60;
    config.bitrateKbps=3000; config.preferredEncoder=QStringLiteral("h264_nvenc"); config.bufferSeconds=10;
    if (!engine.start(config,&error)) { std::printf("Start failed: %s\n",qPrintable(error)); return 6; }
    if (!engine.gpuCandidate() || !engine.submitGpuFrame(device.Get(),texture.Get(),&error)) {
        std::printf("GPU path failed: %s\n",qPrintable(error)); return 7;
    }
    QThread::msleep(2600);
    if (!engine.isRunning()) { std::printf("Encoder stopped: %s\n",qPrintable(engine.lastError())); return 8; }
    if (!engine.saveSnapshot(2.0,QStringLiteral("out/gpu-probe.mp4"),&error)) {
        std::printf("Save failed: %s\n",qPrintable(error)); return 9;
    }
    engine.stop(); std::puts("GPU replay saved to out/gpu-probe.mp4");
    dr::logging::shutdown(); return 0;
}
