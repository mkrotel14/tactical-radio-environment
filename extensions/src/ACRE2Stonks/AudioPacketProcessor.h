#pragma once

// End-to-end in-memory binary packet -> TRE callback -> binary packet boundary.
// The host's authenticated audio IPC worker will call this once per packet.

#include "AudioProcessor.h"
#include <cstddef>
#include <cstdint>
#include <vector>

namespace stonks_rr {

inline bool processAudioPacket(const std::uint8_t *packet, std::size_t length,
                               AudioProcessor &processor,
                               std::vector<std::uint8_t> &response) {
    AudioFrame input;
    if (!decodeAudio(packet, length, input)) return false;
    AudioFrame output;
    if (!processAudioFrame(input, processor, output)) return false;
    return encodeAudio(output, response);
}

} // namespace stonks_rr
