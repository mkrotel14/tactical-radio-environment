#include "../src/ACRE2Stonks/AudioPacketProcessor.h"
#include <cassert>
#include <vector>

struct Processor : stonks_rr::AudioProcessor {
    bool processRemote(std::uint16_t id, std::int16_t *data,
                       std::uint32_t frames, std::uint8_t channels) override {
        if (id != 42 || frames != 2 || channels != 1) return false;
        data[0] = 11;
        return true;
    }
    bool processMic(std::int16_t *data, std::uint32_t frames,
                    std::uint8_t channels) override {
        if (frames != 2 || channels != 1) return false;
        data[0] = 12;
        return true;
    }
    bool mix(std::int16_t *data, std::uint32_t frames,
             std::uint8_t channels) override {
        if (frames != 2 || channels != 1) return false;
        data[1] = 23;
        return true;
    }
};

int main() {
    using namespace stonks_rr;
    Processor processor;
    std::vector<std::uint8_t> request, response;
    const AudioFrame input{AudioRoute::remotePcmToTre, 42, 1, {10, 20}};
    assert(encodeAudio(input, request));
    assert(processAudioPacket(request.data(), request.size(), processor, response));
    AudioFrame result;
    assert(decodeAudio(response.data(), response.size(), result));
    assert(result.route == AudioRoute::mixedPcmFromTre && result.treId == 0);
    assert((result.samples == std::vector<std::int16_t>{11, 23}));
    const auto prior = response;
    request[5] = 99;
    assert(!processAudioPacket(request.data(), request.size(), processor, response));
    assert(response == prior); // failed packets do not corrupt previous output
}
