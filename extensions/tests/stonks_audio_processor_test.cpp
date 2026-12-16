#include "../src/ACRE2Stonks/AudioProcessor.h"
#include <cassert>

class FakeProcessor final : public stonks_rr::AudioProcessor {
public:
    int remoteCalls = 0, micCalls = 0, mixCalls = 0;
    bool processRemote(std::uint16_t id, std::int16_t *samples,
                       std::uint32_t frames, std::uint8_t channels) override {
        assert(id == 42 && frames == 2 && channels == 1);
        ++remoteCalls;
        samples[0] += 1;
        return true;
    }
    bool processMic(std::int16_t *samples, std::uint32_t frames,
                    std::uint8_t channels) override {
        assert(frames == 2 && channels == 1);
        ++micCalls;
        samples[0] += 2;
        return true;
    }
    bool mix(std::int16_t *samples, std::uint32_t frames,
             std::uint8_t channels) override {
        assert(frames == 2 && channels == 1);
        ++mixCalls;
        samples[1] += 3;
        return true;
    }
};

int main() {
    using namespace stonks_rr;
    FakeProcessor processor;
    AudioFrame result;
    const AudioFrame remote{AudioRoute::remotePcmToTre, 42, 1, {10, 20}};
    assert(processAudioFrame(remote, processor, result));
    assert(result.route == AudioRoute::mixedPcmFromTre && result.treId == 0);
    assert((result.samples == std::vector<std::int16_t>{11, 23}));
    assert(processor.remoteCalls == 1 && processor.mixCalls == 1);
    const AudioFrame mic{AudioRoute::micToTre, 0, 1, {10, 20}};
    assert(processAudioFrame(mic, processor, result));
    assert(result.route == AudioRoute::micFromTre);
    assert((result.samples == std::vector<std::int16_t>{12, 20}));
    assert(processor.micCalls == 1);
    assert(!processAudioFrame(result, processor, result));
    const AudioFrame invalid{AudioRoute::remotePcmToTre, 0, 1, {1}};
    assert(!processAudioFrame(invalid, processor, result));
}
