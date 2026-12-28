#pragma once
#include "audio/AudioMixer.hpp"
#include "audio/MicrophoneGain.hpp"
#include "encode/AudioEncoder.hpp"

namespace dr {
// Operates on synchronised, processed input blocks. When present, the
// second encoder receives the microphone alone. Never mix it back into track 0.
inline bool encodeRecordingAudio(AudioMixer::Tracks& tracks, bool hasMicrophone,
                                 int gain, int frames, int channels, int rate, int64_t pts,
                                 AudioEncoder& primary, AudioEncoder* mic,
                                 float& peak, QString* error)
{
    peak = hasMicrophone ? applyMicrophoneVolume(tracks[1], gain) : 0.0f;
    if (mic) {
        if (!mic->encode(tracks[1].data(), frames, channels, rate, pts, error)) return false;
    } else if (hasMicrophone) AudioMixer::mixIntoPrimary(tracks);
    return primary.encode(tracks[0].data(), frames, channels, rate, pts, error);
}
}
