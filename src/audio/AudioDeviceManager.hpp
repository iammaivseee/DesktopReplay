#pragma once

#include <QList>
#include <QString>

namespace dr {

struct AudioOutputDevice {
    QString id;    // WASAPI endpoint id, for example {0.0.0.00000000}.{...}
    QString name;  // friendly name from PKEY_Device_FriendlyName
    bool isDefault = false;
};

// Enumerates active render endpoints. Used by the Audio settings page and by
// the loopback capture to resolve the configured device.
QList<AudioOutputDevice> enumerateAudioOutputs();

// Empty when no render device is available.
QString defaultAudioOutputId();
QList<AudioOutputDevice> enumerateAudioInputs();
QString defaultAudioInputId();

}  // namespace dr
