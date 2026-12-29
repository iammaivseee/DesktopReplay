#pragma once

#include <array>
#include <memory>
#include <functional>
#include <QByteArray>
#include <QImage>
#include <QPoint>
#include <QSize>
#include <QString>
#include <d3d11.h>
#include <wrl/client.h>

namespace dr {
struct CaptureFrame;

// Convert before crossing adapters. Only the capture thread touches these views.
class Nv12Reader {
public:
    // Submit once, poll before the next capture. A busy staging surface
    // drops the incoming image instead of stalling the game or growing a queue.
    // Only the capture thread acquires leases. A release on another thread
    // can make more slots available, but never invalidates a free slot.
    bool saturated(ID3D11DeviceContext* context, QSize output, QSize source) const {
        if (context!=m_context.Get() || output!=m_size || source!=m_sourceSize) return false;
        for (const auto& slot : m_outputs)
            if (!slot || slot.use_count()==1) return false;
        return true;
    }
    bool pending() const { return m_count != 0; }
    bool full() const { return m_count == m_staging.size(); }
    // The upload callback consumes mapped rows synchronously and must not
    // retain the pointer past the call. A false return requests a host copy.
    using Upload = std::function<bool(const void*, UINT)>;
    QByteArray takeReady(QString* error, const Upload& upload);
    std::shared_ptr<ID3D11Texture2D> convert(const CaptureFrame& frame, ID3D11Texture2D* source,
                                             QSize output, bool& busy, QString* error, bool ownedInput = false);
    bool queue(const CaptureFrame& frame, QSize output, bool captureCursor, QString* error);

private:
    template<class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    HRESULT initialize(ID3D11Device* device, ID3D11DeviceContext* context,
                       ID3D11Texture2D* source, QSize output);
    Ptr<ID3D11DeviceContext> m_context;
    size_t m_head = 0, m_count = 0;
    std::array<QByteArray, 3> m_pixels;
    Ptr<ID3D11VideoContext> m_video;
    Ptr<ID3D11VideoProcessor> m_processor;
    Ptr<ID3D11VideoProcessorEnumerator> m_enumerator;
    Ptr<ID3D11Texture2D> m_inputCopy;
    Ptr<ID3D11VideoProcessorInputView> m_copyView;
    Ptr<ID3D11VideoProcessorInputView> m_composedView;
    ID3D11Texture2D* m_composedSource = nullptr; // Kept alive by m_composedView.
    struct Cursor { QImage image; QPoint topLeft; };
    std::array<Cursor, 2> m_cursors;
    QSize m_sourceSize;
    struct Surface {
        Ptr<ID3D11VideoProcessorOutputView> view;
        Ptr<ID3D11Texture2D> texture;
    };
    Ptr<ID3D11VideoDevice> m_videoDevice;
    std::array<std::shared_ptr<Surface>, 6> m_outputs;
    std::array<Ptr<ID3D11Texture2D>, 2> m_staging;
    QSize m_size;
};

} // namespace dr
