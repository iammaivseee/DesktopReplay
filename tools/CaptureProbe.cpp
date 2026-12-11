#include "capture/DxgiCapture.hpp"
#include "capture/MonitorManager.hpp"
#include "graphics/CursorRenderer.hpp"
#include "graphics/TextureSaver.hpp"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDebug>
#include <QElapsedTimer>
#include <QTextStream>

#include <cstdio>

using namespace dr;

namespace {

QString stateDir()
{
    return QStringLiteral("out");
}

}  // namespace

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("dr_capture_probe"));
    QCoreApplication::setApplicationVersion(QStringLiteral(DR_APP_VERSION));

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("Captures desktop frames through DXGI Desktop Duplication and saves a PNG."));
    parser.addHelpOption();
    parser.addVersionOption();

    const QCommandLineOption framesOption(QStringLiteral("frames"),
                                          QStringLiteral("Number of frames to capture."),
                                          QStringLiteral("count"), QStringLiteral("10"));
    const QCommandLineOption outOption(QStringLiteral("out"),
                                       QStringLiteral("Destination PNG path."),
                                       QStringLiteral("path"),
                                       stateDir() + QStringLiteral("/capture.png"));
    const QCommandLineOption monitorOption(QStringLiteral("monitor"),
                                           QStringLiteral("Monitor id (empty selects the primary monitor)."),
                                           QStringLiteral("id"));
    const QCommandLineOption timeoutOption(QStringLiteral("timeout"),
                                           QStringLiteral("Acquire timeout in milliseconds."),
                                           QStringLiteral("ms"), QStringLiteral("1000"));
    const QCommandLineOption recoverOption(QStringLiteral("recover"),
                                           QStringLiteral("Recreate the duplication session before capturing."));
    const QCommandLineOption listOption(QStringLiteral("list"),
                                        QStringLiteral("List monitors and exit."));

    parser.addOptions({framesOption, outOption, monitorOption, timeoutOption, recoverOption, listOption});
    parser.process(app);

    const QList<MonitorInfo> monitors = MonitorManager::enumerate();

    QTextStream out(stdout);
    out << "Monitors: " << monitors.size() << "\n";
    for (const MonitorInfo& monitor : monitors) {
        out << "  " << monitor.id << "\n"
            << "    name: " << monitor.deviceName << " (" << monitor.friendlyName << ")\n"
            << "    adapter: " << monitor.adapterName << "\n"
            << "    resolution: " << monitor.resolution.width() << "x" << monitor.resolution.height()
            << " @ " << monitor.refreshRateHz << " Hz"
            << " at (" << monitor.desktopRect.x() << "," << monitor.desktopRect.y() << ")"
            << (monitor.primary ? " [primary]" : "") << "\n";
    }
    out.flush();

    if (parser.isSet(listOption)) {
        return monitors.isEmpty() ? 2 : 0;
    }

    MonitorInfo monitor;
    if (!MonitorManager::resolve(parser.value(monitorOption), monitors, &monitor)) {
        out << "ERROR: requested monitor was not found.\n";
        return 2;
    }

    bool framesOk = false;
    const int frameCount = parser.value(framesOption).toInt(&framesOk);
    const int timeoutMs = parser.value(timeoutOption).toInt();
    const QString outputPath = parser.value(outOption);
    if (!framesOk || frameCount <= 0) {
        out << "ERROR: --frames must be a positive integer.\n";
        return 2;
    }
    if (timeoutMs < 0) {
        out << "ERROR: --timeout must be non-negative.\n";
        return 2;
    }

    QString error;
    std::unique_ptr<DxgiCapture> capture = DxgiCapture::create(monitor, &error);
    if (!capture) {
        out << "ERROR: cannot start capture: " << error << "\n";
        return 3;
    }

    if (parser.isSet(recoverOption)) {
        out << "Recovering capture session...\n";
        if (!capture->recover(&error)) {
            out << "ERROR: recovery failed: " << error << "\n";
            return 3;
        }
    }

    QElapsedTimer elapsed;
    elapsed.start();

    int captured = 0;
    int timeouts = 0;
    int recoveries = 0;
    bool saved = false;

    while (captured < frameCount && elapsed.elapsed() < 30000) {
        CaptureFrame frame;
        const CaptureStatus status = capture->acquire(timeoutMs, frame, &error);

        if (status == CaptureStatus::Timeout) {
            ++timeouts;
            continue;
        }

        if (status == CaptureStatus::AccessLost || status == CaptureStatus::DeviceLost) {
            out << "Capture reported " << captureStatusName(status) << "; recovering...\n";
            if (!capture->recover(&error)) {
                out << "ERROR: recovery failed: " << error << "\n";
                return 4;
            }
            ++recoveries;
            continue;
        }

        if (status != CaptureStatus::Frame) {
            out << "ERROR: " << captureStatusName(status) << ": " << error << "\n";
            return 4;
        }

        ++captured;
        out << "frame " << captured << ": accumulated=" << frame.accumulatedFrames
            << " newImage=" << (frame.hasNewImage ? "yes" : "no")
            << " dirty=" << frame.dirtyRects.size() << " moves=" << frame.moveRects.size()
            << " cursor=" << (frame.cursorVisible ? "visible" : "hidden") << " at ("
            << frame.cursorPosition.x << "," << frame.cursorPosition.y << ")"
            << " shape=" << (frame.cursorImage.isNull() ? "none" : "ready")
            << " size=" << capture->frameSize().width() << "x" << capture->frameSize().height() << "\n";

        if (captured == frameCount) {
            QImage image = textureToImage(capture->device(), capture->deviceContext(),
                                          frame.texture.Get(), &error);
            if (!image.isNull() && frame.cursorVisible && !frame.cursorImage.isNull()) {
                drawCursor(image, frame.cursorImage, frame.cursorHotspot,
                           QPoint(static_cast<int>(frame.cursorPosition.x),
                                  static_cast<int>(frame.cursorPosition.y)));
            }
            saved = saveImageAsPng(image, outputPath, &error);
            if (!saved) {
                out << "ERROR: cannot save frame: " << error << "\n";
            }
        }

        capture->releaseFrame();
    }

    if (captured == 0) {
        out << "ERROR: no frames were captured (timeouts=" << timeouts << ").\n";
        return 5;
    }
    if (!saved) {
        out << "ERROR: capture loop ended before a frame could be saved.\n";
        return 5;
    }

    out << "Saved " << outputPath << " after " << captured << " frame(s), " << timeouts
        << " timeout(s), " << recoveries << " recovery/recoveries in " << elapsed.elapsed() << " ms.\n";
    out.flush();
    return 0;
}
