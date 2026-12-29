#include "app/Application.hpp"
#ifdef DR_HAS_ENCODING
#include "replay/ReplayEngine.hpp"
#endif
#include <QClipboard>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>

namespace dr {

QString Application::recordingSummary() const
{
    if (!replayActive()) return tr("Recording is stopped.");
    const auto stats = recordingStats();
    QStringList reasons;
    if (stats["idle"].toBool()) reasons << tr("Static scene. Repeated frames are skipped.");
    else if (stats["queueLimited"].toBool()) reasons << tr("Capture slowed while waiting for a free surface.");
    else if (stats["target"].toInt()>0 && stats["target"].toInt()<stats["activeFps"].toInt())
        reasons << tr("The adaptive profile reduced the frame rate under GPU load.");
    if (stats["busy"].toULongLong()) reasons << tr("The GPU queue filled during this session.");
    if (stats["superseded"].toULongLong()) reasons << tr("New frames replaced frames waiting for encoding.");
    if (stats["restarts"].toULongLong()) reasons << tr("The encoder restarted.");
    if (stats["limitMiB"].toInt()<replayMemoryLimitMiB()) reasons << tr("Low memory reduced the buffer limit.");
    if (!audioWarning().isEmpty()) reasons << audioWarning();
    return reasons.isEmpty() ? tr("No overload or missing audio detected.") : reasons.join(' ');
}

QString Application::diagnosticReport() const
{
    // Allow only fixed keys, counters, booleans and the compiled version.
    // Never serialize the settings, device names, errors or log messages.
    const auto stats = recordingStats();
    QJsonObject report{{"version",version()}, {"recording",replayActive()}, {"configuredFps",videoFps()},
                       {"historySeconds",qRound(replayBufferSeconds())}, {"bufferMiB",qRound(replayMemoryMiB())},
                       {"configuredMiB",replayMemoryLimitMiB()}, {"systemEnabled",systemAudioEnabled()},
                       {"systemActive",audioActive()}, {"micEnabled",microphoneEnabled()},
                       {"micActive",microphoneActive()}, {"merged",mergeAudio()},
                       {"pushToTalk",m_settings.settings().audio.talkKeyIndex>0}, {"exports",replayPendingExports()}};
    for (const auto* key : {"busy","superseded","restarts","target","path","activeFps","limitMiB"})
        report.insert(key,stats.value(key).toLongLong());
    for (const auto* key : {"encoded","fresh","repeated","load","total"})
        report.insert(key,qRound(stats.value(key).toDouble()*10)/10.0);
    report.insert("idle",stats["idle"].toBool());
    report.insert("queueLimited",stats["queueLimited"].toBool());
    return QString::fromUtf8(QJsonDocument(report).toJson(QJsonDocument::Indented));
}

void Application::copyDiagnostics() const
{
    QGuiApplication::clipboard()->setText(diagnosticReport());
}

#ifdef DR_HAS_ENCODING
std::unique_ptr<AudioInput> Application::createProbeInput() const
{
    return std::make_unique<WasapiLoopback>();
}
#endif

bool Application::testMicrophone(int index)
{
#ifdef DR_HAS_ENCODING
    if (m_locked || m_probe || m_meterTimer.isActive() || index<0 || index>=m_audioInputIds.size()) return false;
    m_meter = 0;
    if (microphoneActive() && index==audioInputIndex()) {
        m_replay->microphoneLevel(); // discard peaks sampled before the click
        m_testState = "live";
    } else {
        const auto key = talkVirtualKey(m_settings.settings().audio.talkKeyIndex);
        try {
            m_probe = std::make_unique<MicrophoneProbe>(createProbeInput(),
                m_audioInputIds.at(index),microphoneVolume(),[key]{return !key || (GetAsyncKeyState(int(key)) & 0x8000);});
        } catch (...) {
            return false;
        }
        m_testState = "opening";
    }
    m_testClock.start();
    m_meterTimer.start();
    emit meterChanged();
    return true;
#else
    Q_UNUSED(index);
    return false;
#endif
}

void Application::endMicrophoneTest()
{
    m_meter = 0;
    m_testState.clear();
#ifdef DR_HAS_ENCODING
    if (m_probe) {
        m_probe->cancel();
        m_testState = "closing";
    } else
#endif
    m_meterTimer.stop();
    emit meterChanged();
}

void Application::updateMeter()
{
#ifdef DR_HAS_ENCODING
    if (m_probe) {
        const auto state = m_probe->state();
        if (state==MicrophoneProbe::Closed || state==MicrophoneProbe::Failed) {
            const bool failed = state==MicrophoneProbe::Failed && m_testState!="closing";
            m_probe.reset();
            m_meterTimer.stop();
            m_testState = failed ? "failed" : "";
            m_meter = 0;
            emit meterChanged();
            return;
        }
        if (m_testState=="closing") return;
        if (state==MicrophoneProbe::Listening) m_testState = "probe";
        m_meter = m_probe->takePeak();
    } else {
        if (m_testState=="live" && !microphoneActive()) {
            m_meterTimer.stop();
            m_testState = "failed";
        }
        m_meter = m_replay ? m_replay->microphoneLevel() : 0;
    }
    if (m_meterTimer.isActive() && m_testClock.elapsed()>=15000) endMicrophoneTest();
    else emit meterChanged();
#endif
}

} // namespace dr
