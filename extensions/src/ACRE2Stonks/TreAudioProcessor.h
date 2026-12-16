#pragma once

// Concrete TRE SoundEngine implementation of the portable AudioProcessor API.
// This file deliberately depends on TRE; AudioProcessor.h remains portable.

#include "AudioProcessor.h"
#include "AudioBridge.h"
#include <cstdint>

namespace stonks_rr {

class TreAudioProcessor final : public AudioProcessor {
public:
    bool processRemote(std::uint16_t treId, std::int16_t *samples,
                       std::uint32_t frames, std::uint8_t channels) override {
        return processRemotePcm(treId, samples, frames, channels) == acre::Result::ok;
    }

    bool processMic(std::int16_t *samples, std::uint32_t frames,
                    std::uint8_t channels) override {
        int edited = 0;
        return processCapturedPcm(samples, frames, channels, &edited) == acre::Result::ok;
    }

    bool mix(std::int16_t *samples, std::uint32_t frames,
             std::uint8_t channels) override {
        // Speaker mask zero is a temporary placeholder until the host's
        // actual output-channel layout is available. This is NOT a verified
        // production mix configuration.
        return mixRemotePcm(samples, frames, channels, 0) == acre::Result::ok;
    }
};

} // namespace stonks_rr
