#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace stonks_rr {

// Must match stonks-rr/src/ipc.rs. Transport authentication is the caller's job.
constexpr std::uint32_t kMaxControlBytes = 64 * 1024;

inline bool encodeControlFrame(const std::string &json, std::vector<std::uint8_t> &output) {
    if (json.empty() || json.size() > kMaxControlBytes) return false;
    const auto length = static_cast<std::uint32_t>(json.size());
    output.resize(4 + json.size());
    for (unsigned i = 0; i < 4; ++i) {
        output[i] = static_cast<std::uint8_t>((length >> (8 * i)) & 0xff);
    }
    std::memcpy(output.data() + 4, json.data(), json.size());
    return true;
}

// Decodes one complete frame. The JSON payload must still be schema-validated.
inline bool decodeControlFrame(const std::vector<std::uint8_t> &input, std::string &json) {
    if (input.size() < 4) return false;
    std::uint32_t length = 0;
    for (unsigned i = 0; i < 4; ++i) {
        length |= static_cast<std::uint32_t>(input[i]) << (8 * i);
    }
    if (length == 0 || length > kMaxControlBytes || input.size() != 4u + length) return false;
    json.assign(reinterpret_cast<const char *>(input.data() + 4), length);
    return true;
}

} // namespace stonks_rr
