#pragma once

#include "Engine.h"
#include "SoundEngine.h"
#include "Protocol.h"
#include <cstdint>
#include <limits>

namespace stonks_rr {

// Stonks provides per-peer decoded PCM16; TRE processes it before the final mix.
// The caller must resolve the peer's authenticated LiveKit identity first.
inline acre::Result processRemotePcm(acre::id_t treId, std::int16_t *samples,
                                     std::uint32_t frames, std::uint32_t channels) {
    if (treId == 0 || treId > 65535 || samples == nullptr ||
        frames == 0 || frames > 48000 || channels == 0 || channels > 2 ||
        frames > static_cast<std::uint32_t>(std::numeric_limits<int>::max())) {
        return acre::Result::invalidPacket;
    }
    auto *engine = CEngine::getInstance();
    if (engine == nullptr || engine->getSoundEngine() == nullptr) return acre::Result::error;
    return engine->getSoundEngine()->onEditPlaybackVoiceDataEvent(
        treId, samples, static_cast<int>(frames), static_cast<int>(channels));
}

// TRE's mixer produces the sole remote playback stream; do not play raw LiveKit
// remote tracks in parallel with this output.
inline acre::Result mixRemotePcm(std::int16_t *samples, std::uint32_t frames,
                                 std::uint32_t channels, unsigned speakerMask) {
    if (samples == nullptr || frames == 0 || frames > 48000 || channels == 0 || channels > 2)
        return acre::Result::invalidPacket;
    auto *engine = CEngine::getInstance();
    if (engine == nullptr || engine->getSoundEngine() == nullptr) return acre::Result::error;
    return engine->getSoundEngine()->onEditMixedPlaybackVoiceDataEvent(
        samples, static_cast<int>(frames), static_cast<int>(channels), speakerMask);
}

// TRE can modify captured microphone PCM before Stonks publishes it to LiveKit.
inline acre::Result processCapturedPcm(std::int16_t *samples, std::uint32_t frames,
                                        std::uint32_t channels, int *edited) {
    if (samples == nullptr || edited == nullptr || frames == 0 || frames > 48000 ||
        channels == 0 || channels > 2) return acre::Result::invalidPacket;
    auto *engine = CEngine::getInstance();
    if (engine == nullptr || engine->getSoundEngine() == nullptr) return acre::Result::error;
    return engine->getSoundEngine()->onEditCapturedVoiceDataEvent(
        samples, static_cast<int>(frames), static_cast<int>(channels), edited);
}

} // namespace stonks_rr
