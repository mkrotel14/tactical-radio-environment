#include "../src/ACRE2Stonks/AudioWire.h"
#include <cassert>
#include <cstdint>
#include <vector>

int main() {
    using namespace stonks_rr;
    const AudioFrame input{AudioRoute::remotePcmToTre, 42, 1, {-32768, -100, 0, 100, 32767}};
    std::vector<std::uint8_t> bytes;
    assert(encodeAudio(input, bytes));
    // Fixed cross-language fixture: Rust's write_audio must produce these bytes.
    const std::vector<std::uint8_t> expected = {
        20,0,0,0, 1,3,1,0, 42,0, 5,0,0,0,
        0,128, 156,255, 0,0, 100,0, 255,127
    };
    assert(bytes == expected);
    AudioFrame output;
    assert(decodeAudio(bytes.data(), bytes.size(), output));
    assert(output.route == input.route);
    assert(output.treId == input.treId);
    assert(output.channels == input.channels);
    assert(output.samples == input.samples);

    bytes[10] = 6; // mismatched sample count
    assert(!decodeAudio(bytes.data(), bytes.size(), output));
    bytes = expected;
    bytes[5] = 99; // unknown route
    assert(!decodeAudio(bytes.data(), bytes.size(), output));
    bytes = expected;
    bytes.pop_back(); // truncated
    assert(!decodeAudio(bytes.data(), bytes.size(), output));
    return 0;
}
