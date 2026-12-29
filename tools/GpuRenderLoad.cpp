// Standalone, bounded 1080p D3D11 workload. A separate PID is important:
// the recorder intentionally excludes its own GPU work from PDH samples.
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <numeric>
#include <vector>
#include "capture/FramePacer.hpp"

using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;

int main(int argc, char** argv)
{
    if (argc != 2 || (std::strcmp(argv[1], "--nvidia") && std::strcmp(argv[1], "--intel"))) return 1;
    const UINT vendor = std::strcmp(argv[1], "--intel") ? 0x10de : 0x8086;
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return 2;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    for (UINT i = 0; ; ++i) {
        ComPtr<IDXGIAdapter1> adapter;
        if (FAILED(factory->EnumAdapters1(i, &adapter))) return 3;
        DXGI_ADAPTER_DESC1 desc{};
        if (SUCCEEDED(adapter->GetDesc1(&desc)) && desc.VendorId == vendor
            && SUCCEEDED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0,
                nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &ctx))) break;
    }

    constexpr char source[] = R"(
        float4 vertex(uint i : SV_VertexID) : SV_Position {
            return float4(i == 1 ? 3 : -1, i == 2 ? -3 : 1, 0, 1);
        }
        float4 pixel(float4 p : SV_Position) : SV_Target {
            float2 uv = p.xy / float2(1920,1080);
            float4 v = float4(uv, 1-uv);
            [loop] for (int i=0; i<128; ++i)
                v = frac(sin(v.wxyz * 1.77 + v.yzwx) + v);
            return v;
        }
    )";
    ComPtr<ID3DBlob> vs, ps;
    if (FAILED(D3DCompile(source, sizeof(source)-1, nullptr, nullptr, nullptr, "vertex", "vs_5_0", 0, 0, &vs, nullptr))
        || FAILED(D3DCompile(source, sizeof(source)-1, nullptr, nullptr, nullptr, "pixel", "ps_5_0", 0, 0, &ps, nullptr))) return 4;
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> pixel;
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11RenderTargetView> view;
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = 1920;
    desc.Height = 1080;
    desc.SampleDesc.Count = desc.ArraySize = desc.MipLevels = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (FAILED(device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &vertex))
        || FAILED(device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &pixel))
        || FAILED(device->CreateTexture2D(&desc, nullptr, &texture))
        || FAILED(device->CreateRenderTargetView(texture.Get(), nullptr, &view))) return 5;

    const D3D11_VIEWPORT viewport{0, 0, 1920, 1080, 0, 1};
    ctx->RSSetViewports(1, &viewport);
    ctx->OMSetRenderTargets(1, view.GetAddressOf(), nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vertex.Get(), nullptr, 0);
    ctx->PSSetShader(pixel.Get(), nullptr, 0);
    D3D11_QUERY_DESC query{D3D11_QUERY_EVENT, 0};
    std::array<ComPtr<ID3D11Query>, 3> fences;
    for (auto& f : fences) if (FAILED(device->CreateQuery(&query, &f))) return 6;

    using namespace std::chrono_literals;
    std::vector<double> intervals;
    dr::FramePacer pacer;
    const auto start = Clock::now();
    auto last = start;
    for (unsigned i = 0; Clock::now() - start < 12s; ++i) {
        auto* fence = fences[i % fences.size()].Get();
        if (i >= fences.size()) {
            HRESULT hr;
            while ((hr = ctx->GetData(fence, nullptr, 0, D3D11_ASYNC_GETDATA_DONOTFLUSH)) == S_FALSE) {
                if (Clock::now() - last > 2s) return 7;
                pacer.waitUntil(Clock::now() + 150us);
            }
            if (FAILED(hr)) return 8;
            const auto now = Clock::now();
            if (last - start >= 3s) intervals.push_back(std::chrono::duration<double>(now - last).count());
            last = now;
        }
        // Keep fast discrete GPUs busy between submissions as well.
        for (int pass = 0; pass < (vendor == 0x10de ? 3 : 1); ++pass)
            ctx->Draw(3, 0);
        ctx->End(fence);
        ctx->Flush();
    }
    if (intervals.size() < 20) return 9;
    std::sort(intervals.rbegin(), intervals.rend());
    const auto slow = (intervals.size() + 99) / 100;
    std::printf("Offscreen vendor=%04x frames=%zu fps=%.2f low1=%.2f p95ms=%.3f\n", vendor, intervals.size(),
        intervals.size() / std::accumulate(intervals.begin(), intervals.end(), 0.0),
        slow / std::accumulate(intervals.begin(), intervals.begin() + slow, 0.0),
        1000.0 * intervals[intervals.size() / 20]);
}
