#include "audio/AudioDeviceManager.hpp"

#include "diagnostics/Logger.hpp"

#include <QByteArray>

#include <windows.h>

#include <initguid.h>
#include <mmdeviceapi.h>
#include <propkeydef.h>
#include <functiondiscoverykeys_devpkey.h>

#include <combaseapi.h>
#include <propvarutil.h>

namespace dr {
namespace {

// Some callers run on the UI thread where COM may already be initialised in a
// different apartment. In that case RPC_E_CHANGED_MODE is not an error for the
// short-lived enumeration; we simply must not call CoUninitialize.
class ComScope {
public:
    ComScope()
    {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        m_initialised = SUCCEEDED(hr);
    }

    ~ComScope()
    {
        if (m_initialised) {
            CoUninitialize();
        }
    }

    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;

private:
    bool m_initialised = false;
};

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

static QList<AudioOutputDevice> enumerateDevices(bool input)
{
    ComScope com;

    IMMDeviceEnumerator* enumerator = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                __uuidof(IMMDeviceEnumerator),
                                reinterpret_cast<void**>(&enumerator)))
        || enumerator == nullptr) {
        DR_LOG_WARN("WASAPI: cannot create the device enumerator");
        return {};
    }

    const QString defaultId = input ? defaultAudioInputId() : defaultAudioOutputId();

    IMMDeviceCollection* collection = nullptr;
    QList<AudioOutputDevice> devices;
    if (SUCCEEDED(enumerator->EnumAudioEndpoints(input ? eCapture : eRender, DEVICE_STATE_ACTIVE, &collection))
        && collection != nullptr) {
        UINT count = 0;
        collection->GetCount(&count);
        for (UINT index = 0; index < count; ++index) {
            IMMDevice* device = nullptr;
            if (FAILED(collection->Item(index, &device)) || device == nullptr) {
                continue;
            }
            LPWSTR id = nullptr;
            AudioOutputDevice info;
            if (SUCCEEDED(device->GetId(&id)) && id != nullptr) {
                info.id = QString::fromWCharArray(id);
                CoTaskMemFree(id);
            }
            info.name = friendlyName(device);
            if (info.name.isEmpty()) {
                info.name = info.id;
            }
            info.isDefault = !info.id.isEmpty() && info.id == defaultId;
            devices.append(info);
            device->Release();
        }
        collection->Release();
    }
    enumerator->Release();
    return devices;
}

static QString defaultDeviceId(bool input)
{
    ComScope com;

    IMMDeviceEnumerator* enumerator = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                __uuidof(IMMDeviceEnumerator),
                                reinterpret_cast<void**>(&enumerator)))
        || enumerator == nullptr) {
        return {};
    }

    IMMDevice* device = nullptr;
    QString id;
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(input ? eCapture : eRender, eConsole, &device))
        && device != nullptr) {
        LPWSTR value = nullptr;
        if (SUCCEEDED(device->GetId(&value)) && value != nullptr) {
            id = QString::fromWCharArray(value);
            CoTaskMemFree(value);
        }
        device->Release();
    }
    enumerator->Release();
    return id;
}

QList<AudioOutputDevice> enumerateAudioOutputs() { return enumerateDevices(false); }
QList<AudioOutputDevice> enumerateAudioInputs() { return enumerateDevices(true); }
QString defaultAudioOutputId() { return defaultDeviceId(false); }
QString defaultAudioInputId() { return defaultDeviceId(true); }

}  // namespace dr
