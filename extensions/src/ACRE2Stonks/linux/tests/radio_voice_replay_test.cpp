#include "AudioTick.h"
#include "RadioVoice.h"

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <limits>

using namespace stonks_rr::linux_audio;
using namespace tre::dsp;

namespace {

constexpr std::size_t numQuanta = 8;
constexpr std::size_t numFrames = numQuanta * framesPerTick;
constexpr RadioSetup setup{RadioProfile::analog, RadioModel::intercom,
                           RadioModel::intercom, RadioModel::vehicleSpeaker};

std::int16_t toPcm(float sample) {
    return toShort(std::clamp(sample, -1.0f, 1.0f) * 32767.0f);
}

// Test-only: no game routing, capture, spatial audio, or binding to CSoundEngine.
// The wired path is deterministic; the FM and digital link models have per-instance RNG state.
struct IntercomReplay final : TickProcessor {
    std::array<PeerHandle, 2> handles;
    std::array<RadioVoice, 2> voices;
    std::size_t renders = 0;

    bool processMic(std::int16_t *, std::uint32_t) noexcept override { return false; }

    bool render(Quantum quantum, const PeerInput *peers, std::size_t count,
                StereoMix &mix) noexcept override {
        assert(quantum == renders++ && count == handles.size());
        for (std::size_t p = 0; p < count; ++p) {
            const auto found = std::find(handles.begin(), handles.end(), peers[p].peer);
            assert(found != handles.end());
            const auto link = static_cast<std::size_t>(found - handles.begin());
            const auto &pcm = peers[p].pcm;
            assert(pcm.samples && pcm.channels == 1 && pcm.sampleCount == framesPerTick);
            std::array<float, framesPerTick> mono;
            for (std::size_t i = 0; i < mono.size(); ++i) mono[i] = pcm.samples[i] / 32768.0f;
            voices[link].process(mono.data(), static_cast<int>(mono.size()), 1.0f, setup, false, link == 1);
            StereoPcm stem;
            for (std::size_t i = 0; i < mono.size(); ++i) stem[2 * i] = stem[2 * i + 1] = toPcm(mono[i]);
            if (!mix.add(stem)) return false;
        }
        return true;
    }
};

} // namespace

int main() {
    assert(codecFor(setup) == VoiceCodec::wired);
    IntercomReplay processor;
    AudioTick ticks(processor);
    processor.handles = {ticks.addPeer(27), ticks.addPeer(11)};
    std::array<std::array<std::int16_t, numFrames>, 2> source{};
    std::array<std::array<float, numFrames>, 2> reference{};
    for (std::size_t link = 0; link < source.size(); ++link) {
        for (std::size_t f = 0; f < numFrames; ++f) {
            // Different repeating ramps; neither period fits evenly into a tick.
            const int period = link == 0 ? 109 : 67;
            source[link][f] = static_cast<std::int16_t>((static_cast<int>(f) * 2 % period - period / 2) * 330);
            reference[link][f] = source[link][f] / 32768.0f;
        }
        RadioVoice voice;
        voice.process(reference[link].data(), static_cast<int>(numFrames), 1.0f, setup, false, link == 1);
        assert(std::any_of(reference[link].begin(), reference[link].end(),
                           [](float sample) { return toPcm(sample) != 0; }));
    }

    bool differsFromRaw = false;
    TickOutput output;
    for (Quantum q = 0; q < numQuanta; ++q) {
        const auto offset = static_cast<std::size_t>(q) * framesPerTick;
        for (std::size_t link = 0; link < source.size(); ++link) {
            const PcmView pcm{source[link].data() + offset, framesPerTick, sampleRate, 1};
            assert(ticks.submitPeer(q, processor.handles[link], pcm) == SubmitResult::accepted);
        }
        ticks.tick(output);
        assert(output.quantum == q && output.playbackReady && output.micChannels == 0);
        for (std::size_t i = 0; i < framesPerTick; ++i) {
            const auto f = offset + i;
            const auto summed = static_cast<int>(toPcm(reference[0][f])) + toPcm(reference[1][f]);
            const auto expected = std::clamp(summed, static_cast<int>(std::numeric_limits<std::int16_t>::min()),
                                             static_cast<int>(std::numeric_limits<std::int16_t>::max()));
            assert(output.playback[2 * i] == expected && output.playback[2 * i + 1] == expected);
            differsFromRaw |= expected != source[0][f] + source[1][f];
        }
    }
    assert(processor.renders == numQuanta && differsFromRaw);
    std::puts("radio_voice_replay_test: passed (two wired TRE streams, 8 ticks)");
}
