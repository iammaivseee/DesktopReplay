#include "capture/DxgiCapture.hpp"
#include "capture/MonitorManager.hpp"
#include "encode/VideoEncoder.hpp"
#include "graphics/CursorRenderer.hpp"
#include "graphics/TextureSaver.hpp"
#include "replay/ReplayBuffer.hpp"
#include "replay/SnapshotExporter.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
}

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QImage>
#include <QTextStream>

using namespace dr;

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("dr_buffer_probe"));
    QCoreApplication::setApplicationVersion(QStringLiteral(DR_APP_VERSION));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral(
        "Records the desktop into an in-memory replay buffer, then exports the last "
        "N seconds to MP4 without re-encoding."));
    parser.addHelpOption();
    parser.addVersionOption();

    const QCommandLineOption secondsOption(QStringLiteral("seconds"),
                                           QStringLiteral("Recording duration in seconds."),
                                           QStringLiteral("value"), QStringLiteral("15"));
    const QCommandLineOption bufferOption(
        QStringLiteral("buffer"), QStringLiteral("Seconds of video kept in the RAM buffer."),
        QStringLiteral("value"), QStringLiteral("10"));
    const QCommandLineOption clipOption(QStringLiteral("clip"),
                                        QStringLiteral("Seconds exported from the end of the buffer."),
                                        QStringLiteral("value"), QStringLiteral("5"));
    const QCommandLineOption memoryOption(QStringLiteral("memory"),
                                          QStringLiteral("Buffer memory limit in MiB (0 = no limit)."),
                                          QStringLiteral("value"), QStringLiteral("512"));
    const QCommandLineOption outOption(QStringLiteral("out"),
                                       QStringLiteral("Destination MP4 path."), QStringLiteral("path"),
                                       QStringLiteral("out/replay.mp4"));
    const QCommandLineOption monitorOption(QStringLiteral("monitor"),
                                           QStringLiteral("Monitor id (empty selects the primary)."),
                                           QStringLiteral("id"));
    const QCommandLineOption fpsOption(QStringLiteral("fps"), QStringLiteral("Output frame rate."),
                                       QStringLiteral("value"), QStringLiteral("30"));
    const QCommandLineOption bitrateOption(QStringLiteral("bitrate"),
                                           QStringLiteral("Target bitrate in kbit/s."),
                                           QStringLiteral("value"), QStringLiteral("12000"));
    const QCommandLineOption encoderOption(
        QStringLiteral("encoder"),
        QStringLiteral("Preferred encoder: h264_nvenc, h264_qsv, libx264 or auto."),
        QStringLiteral("name"), QStringLiteral("h264_nvenc"));

    parser.addOptions({secondsOption, bufferOption, clipOption, memoryOption, outOption,
                       monitorOption, fpsOption, bitrateOption, encoderOption});
    parser.process(app);

    QTextStream out(stdout);

    bool secondsOk = false;
    const double seconds = parser.value(secondsOption).toDouble(&secondsOk);
    bool bufferOk = false;
    const double bufferSeconds = parser.value(bufferOption).toDouble(&bufferOk);
    bool clipOk = false;
    const double clipSeconds = parser.value(clipOption).toDouble(&clipOk);
    bool memoryOk = false;
    const int memoryMiB = parser.value(memoryOption).toInt(&memoryOk);
    bool fpsOk = false;
    const int fps = parser.value(fpsOption).toInt(&fpsOk);
    bool bitrateOk = false;
    const int bitrate = parser.value(bitrateOption).toInt(&bitrateOk);

    if (!secondsOk || seconds <= 0.0 || seconds > 600.0) {
        out << "ERROR: --seconds must be between 0 and 600.\n";
        return 2;
    }
    if (!bufferOk || bufferSeconds <= 0.0 || bufferSeconds > seconds) {
        out << "ERROR: --buffer must be positive and not greater than --seconds.\n";
        return 2;
    }
    if (!clipOk || clipSeconds <= 0.0 || clipSeconds > bufferSeconds) {
        out << "ERROR: --clip must be positive and not greater than --buffer.\n";
        return 2;
    }
    if (!memoryOk || memoryMiB < 0) {
        out << "ERROR: --memory must be zero or positive.\n";
        return 2;
    }
    if (!fpsOk || fps <= 0 || fps > 240) {
        out << "ERROR: --fps must be between 1 and 240.\n";
        return 2;
    }
    if (!bitrateOk || bitrate < 500) {
        out << "ERROR: --bitrate must be at least 500 kbit/s.\n";
        return 2;
    }

    const QList<MonitorInfo> monitors = MonitorManager::enumerate();
    MonitorInfo monitor;
    if (!MonitorManager::resolve(parser.value(monitorOption), monitors, &monitor)) {
        out << "ERROR: requested monitor was not found.\n";
        return 2;
    }

    QString error;
    std::unique_ptr<DxgiCapture> capture = DxgiCapture::create(monitor, &error);
    if (!capture) {
        out << "ERROR: cannot start capture: " << error << "\n";
        return 3;
    }

    QString encoderName = parser.value(encoderOption).trimmed();
    if (encoderName.compare(QStringLiteral("auto"), Qt::CaseInsensitive) == 0) {
        encoderName.clear();
    }

    ReplayBuffer buffer(1, fps);
    const size_t memoryLimitBytes =
        memoryMiB > 0 ? static_cast<size_t>(memoryMiB) * 1024u * 1024u : 0;

    VideoEncoderConfig config;
    config.size = capture->frameSize();
    config.fps = fps;
    config.bitrateKbps = bitrate;
    config.preferredEncoder = encoderName;

    QElapsedTimer timer;
    timer.start();

    config.onPacket = [&buffer, &timer, bufferSeconds, memoryLimitBytes](const AVPacket& packet) {
        buffer.push(packet, timer.nsecsElapsed(), 1);
        buffer.trim(bufferSeconds, memoryLimitBytes);
    };

    std::unique_ptr<VideoEncoder> encoder = VideoEncoder::create(config, &error);
    if (!encoder) {
        out << "ERROR: cannot initialise the encoder:\n" << error << "\n";
        return 4;
    }

    out << "Recording " << monitor.deviceName << " at " << config.size.width() << "x"
        << config.size.height() << " via " << encoder->encoderName() << " ("
        << encoder->pixelFormatName() << "), " << fps << " fps, " << bitrate
        << " kbit/s for " << seconds << " s; buffer " << bufferSeconds << " s / "
        << memoryMiB << " MiB.\n";
    out.flush();

    const qint64 durationMs = static_cast<qint64>(seconds * 1000.0);
    QImage lastImage;
    int64_t nextPts = 0;
    int capturedImages = 0;
    int timeouts = 0;
    int recoveries = 0;
    int skipped = 0;

    while (timer.elapsed() < durationMs) {
        CaptureFrame frame;
        const CaptureStatus status = capture->acquire(20, frame, &error);

        if (status == CaptureStatus::Frame) {
            if (frame.hasNewImage) {
                QImage image = textureToImage(capture->device(), capture->deviceContext(),
                                              frame.texture.Get(), &error);
                if (image.isNull()) {
                    out << "ERROR: cannot read the captured frame: " << error << "\n";
                    return 5;
                }
                if (frame.cursorVisible && !frame.cursorImage.isNull()) {
                    drawCursor(image, frame.cursorImage, frame.cursorHotspot,
                               QPoint(static_cast<int>(frame.cursorPosition.x),
                                      static_cast<int>(frame.cursorPosition.y)));
                }
                lastImage = image;
                ++capturedImages;
            }
            capture->releaseFrame();
        } else if (status == CaptureStatus::Timeout) {
            ++timeouts;
        } else if (status == CaptureStatus::AccessLost || status == CaptureStatus::DeviceLost) {
            if (!capture->recover(&error)) {
                out << "ERROR: capture recovery failed: " << error << "\n";
                return 5;
            }
            ++recoveries;
        } else {
            out << "ERROR: capture failed: " << error << "\n";
            return 5;
        }

        if (lastImage.isNull()) {
            continue;
        }

        const int64_t duePts = timer.elapsed() * fps / 1000;
        if (nextPts < duePts) {
            if (duePts - nextPts > fps) {
                skipped += static_cast<int>(duePts - nextPts - 1);
                nextPts = duePts - 1;
            }
            if (!encoder->encodeFrame(lastImage.constBits(), lastImage.bytesPerLine(), nextPts,
                                      &error)) {
                out << "ERROR: encoding failed: " << error << "\n";
                return 5;
            }
            ++nextPts;
        }
    }

    if (lastImage.isNull()) {
        out << "ERROR: no desktop frames were captured.\n";
        return 6;
    }

    // Codec parameters must be captured before finish() frees the encoder.
    const VideoStreamInfo streamInfo = encoder->streamInfo();

    if (!encoder->finish(&error)) {
        out << "ERROR: cannot finalise the encoder: " << error << "\n";
        return 5;
    }

    const ReplayBufferStats buffered = buffer.stats();
    out << "Buffer: " << buffered.packetCount << " packet(s), " << buffered.gopCount
        << " GOP(s), " << QString::number(buffered.durationSeconds, 'f', 2) << " s, "
        << (buffered.memoryBytes / (1024.0 * 1024.0)) << " MiB, " << buffered.evictedPackets
        << " evicted packet(s).\n";

    const std::vector<ReplayPacketPtr> snapshot = buffer.snapshotLastSeconds(clipSeconds);
    if (snapshot.empty()) {
        out << "ERROR: the buffer does not contain a decodable snapshot.\n";
        return 7;
    }

    const int64_t snapshotFirst = snapshot.front()->packet->pts;
    const int64_t snapshotLast = snapshot.back()->packet->pts;
    const double snapshotSeconds =
        static_cast<double>(snapshotLast - snapshotFirst) * streamInfo.timeBaseNum
        / streamInfo.timeBaseDen;

    const QString outputPath = parser.value(outOption);
    QDir().mkpath(QFileInfo(outputPath).absolutePath());
    if (!exportSnapshotToMp4(snapshot, streamInfo, outputPath, &error)) {
        out << "ERROR: cannot export the snapshot: " << error << "\n";
        return 8;
    }

    const QFileInfo file(outputPath);
    out << "Exported " << outputPath << " (" << file.size() << " bytes), " << snapshot.size()
        << " packet(s), " << QString::number(snapshotSeconds, 'f', 2)
        << " s of video, from a " << buffered.packetCount << "-packet buffer; " << capturedImages
        << " captured image(s), " << timeouts << " timeout(s), " << recoveries
        << " recoveries, " << skipped << " duplicated/dropped slot(s) in " << timer.elapsed()
        << " ms.\n";
    out.flush();
    return 0;
}
