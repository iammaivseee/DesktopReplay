#include <windows.h>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <cstdio>
using Microsoft::WRL::ComPtr;
int main() {
    ComPtr<IDXGIFactory1> factory;
    HRESULT hr = CreateDXGIFactory1(IID_PPV_ARGS(&factory));
    if (FAILED(hr)) return 1;
    ComPtr<ID3D11Device> devices[2];
    ComPtr<ID3D11DeviceContext> contexts[2];
    unsigned vendors[] = {0x8086, 0x10de};
    for (unsigned i=0;i<2;++i) {
        for (UINT n=0;;++n) {
            ComPtr<IDXGIAdapter1> adapter;
            if (factory->EnumAdapters1(n,&adapter)==DXGI_ERROR_NOT_FOUND) break;
            DXGI_ADAPTER_DESC1 desc{}; adapter->GetDesc1(&desc);
            if (desc.VendorId != vendors[i]) continue;
            hr = D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&devices[i],nullptr,&contexts[i]);
            if (SUCCEEDED(hr)) break;
        }
        if (!devices[i]) { std::printf("Device %u unavailable: 0x%08lx\n",i,hr); return 2; }
    }
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width=1920; desc.Height=1080; desc.MipLevels=1; desc.ArraySize=1;
    desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM; desc.SampleDesc.Count=1;
    desc.Usage=D3D11_USAGE_DEFAULT; desc.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
    desc.MiscFlags=D3D11_RESOURCE_MISC_SHARED_NTHANDLE|D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
    ComPtr<ID3D11Texture2D> source, target;
    hr=devices[0]->CreateTexture2D(&desc,nullptr,&source);
    if (FAILED(hr)) { std::printf("Create shared texture: 0x%08lx\n",hr); return 3; }
    ComPtr<IDXGIResource1> resource; hr=source.As(&resource);
    if (FAILED(hr)) return 4;
    HANDLE handle=nullptr; hr=resource->CreateSharedHandle(nullptr,DXGI_SHARED_RESOURCE_READ|DXGI_SHARED_RESOURCE_WRITE,nullptr,&handle);
    if (FAILED(hr)) { std::printf("Create shared handle: 0x%08lx\n",hr); return 5; }
    ComPtr<ID3D11Device1> device1; hr=devices[1].As(&device1);
    if (SUCCEEDED(hr)) hr=device1->OpenSharedResource1(handle,IID_PPV_ARGS(&target));
    CloseHandle(handle);
    if (FAILED(hr)) { std::printf("Open Intel texture on NVIDIA: 0x%08lx\n",hr); return 6; }
    std::puts("Shared texture opened on NVIDIA; pixel transfer and synchronization are not yet verified.");
    return 0;
}
