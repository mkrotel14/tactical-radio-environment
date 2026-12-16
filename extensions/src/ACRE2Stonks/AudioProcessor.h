#pragma once

// Portable processing dispatcher for Stonks RR PCM frames.
// The callback adapter can call TRE SoundEngine on the platform host.
// No IPC, Windows API, TeamSpeak, or audio-device dependencies.

#include "AudioWire.h"
#include <cstdint>

namespace stonks_rr {

class AudioProcessor {
public:
    virtual ~AudioProcessor() = default;
    virtual bool processRemote(std::uint16_t treId, std::int16_t *samples,
                               std::uint32_t frames, std::uint8_t channels) = 0;
    virtual bool processMic(std::int16_t *samples, std::uint32_t frames,
                            std::uint8_t channels) = 0;
    virtual bool mix(std::int16_t *samples, std::uint32_t frames,
                     std::uint8_t channels) = 0;
};

// The incoming frame is validated before invoking any engine callback.
// Processing is in-place, and route conversion makes the direction explicit.
inline bool processAudioFrame(const AudioFrame &input, AudioProcessor &processor,
                              AudioFrame &output) {
    if (!validAudio(input)) return false;
    AudioFrame result = input;
    const auto frames = static_cast<std::uint32_t>(result.samples.size() / result.channels);
    bool success = false;
    switch (input.route) {
    case AudioRoute::remotePcmToTre:
        success = processor.processRemote(input.treId, result.samples.data(), frames, result.channels) &&
            processor.mix(result.samples.data(), frames, result.channels);
        result.route = AudioRoute::mixedPcmFromTre;
        result.treId = 0;
        break;
    case AudioRoute::micToTre:
        success = processor.processMic(result.samples.data(), frames, result.channels);
        result.route = AudioRoute::micFromTre;
        break;
    case AudioRoute::micFromTre:
    case AudioRoute::mixedPcmFromTre:
        return false; // output routes cannot be submitted as input
    }
    if (!success || !validAudio(result)) return false;
    output = std::move(result);
    return true;
}

} // namespace stonks_rr
