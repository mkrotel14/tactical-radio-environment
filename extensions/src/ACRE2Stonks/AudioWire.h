#pragma once

// Portable Stonks RR PCM16 wire format; no Windows or TeamSpeak dependencies.
// A dedicated authenticated transport must carry these frames.

#include <cstddef>
#include <cstdint>
#include <vector>
#include <utility>

namespace stonks_rr {

enum class AudioRoute : std::uint8_t {
    micToTre = 1, micFromTre = 2, remotePcmToTre = 3, mixedPcmFromTre = 4
};

struct AudioFrame {
    AudioRoute route = AudioRoute::micToTre;
    std::uint16_t treId = 0;
    std::uint8_t channels = 1;
    std::vector<std::int16_t> samples;
};

constexpr std::size_t maxPcmSamples = 48000;
constexpr std::size_t maxAudioBody = 10 + maxPcmSamples * 2;

inline bool validAudio(const AudioFrame &frame) {
    const auto route = static_cast<std::uint8_t>(frame.route);
    return route >= 1 && route <= 4 &&
        frame.channels >= 1 && frame.channels <= 2 &&
        !frame.samples.empty() && frame.samples.size() <= maxPcmSamples &&
        frame.samples.size() % frame.channels == 0 &&
        ((frame.route == AudioRoute::remotePcmToTre) == (frame.treId != 0));
}

inline void put16(std::vector<std::uint8_t> &out, std::uint16_t value) {
    out.push_back(static_cast<std::uint8_t>(value));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
}

inline void put32(std::vector<std::uint8_t> &out, std::uint32_t value) {
    put16(out, static_cast<std::uint16_t>(value));
    put16(out, static_cast<std::uint16_t>(value >> 16));
}

inline std::uint16_t get16(const std::uint8_t *data) {
    return static_cast<std::uint16_t>(data[0]) |
        static_cast<std::uint16_t>(static_cast<std::uint16_t>(data[1]) << 8);
}

inline std::uint32_t get32(const std::uint8_t *data) {
    return static_cast<std::uint32_t>(get16(data)) |
        (static_cast<std::uint32_t>(get16(data + 2)) << 16);
}

// Encodes the full length-prefixed packet.
inline bool encodeAudio(const AudioFrame &frame, std::vector<std::uint8_t> &out) {
    if (!validAudio(frame)) return false;
    std::vector<std::uint8_t> packet;
    packet.reserve(14 + frame.samples.size() * 2);
    put32(packet, static_cast<std::uint32_t>(10 + frame.samples.size() * 2));
    packet.push_back(1); // wire version
    packet.push_back(static_cast<std::uint8_t>(frame.route));
    packet.push_back(frame.channels);
    packet.push_back(0); // reserved
    put16(packet, frame.treId);
    put32(packet, static_cast<std::uint32_t>(frame.samples.size()));
    for (const auto sample : frame.samples)
        put16(packet, static_cast<std::uint16_t>(sample));
    out.swap(packet);
    return true;
}

// Decodes exactly one packet. The caller must bound reads before allocation.
inline bool decodeAudio(const std::uint8_t *data, std::size_t size, AudioFrame &out) {
    if (data == nullptr || size < 16 || size > maxAudioBody + 4) return false;
    const auto body = get32(data);
    if (body < 12 || body > maxAudioBody || static_cast<std::size_t>(body) + 4 != size)
        return false;
    if (data[4] != 1 || data[7] != 0) return false;
    const auto count = get32(data + 10);
    if (count == 0 || count > maxPcmSamples ||
        body != 10 + count * 2) return false;
    AudioFrame frame;
    frame.route = static_cast<AudioRoute>(data[5]);
    frame.channels = data[6];
    frame.treId = get16(data + 8);
    frame.samples.reserve(count);
    for (std::size_t i = 0; i < count; ++i)
        frame.samples.push_back(static_cast<std::int16_t>(get16(data + 14 + i * 2)));
    if (!validAudio(frame)) return false;
    out = std::move(frame);
    return true;
}

} // namespace stonks_rr
