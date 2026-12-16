#include "AudioTick.h"

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <limits>

using namespace stonks_rr::linux_audio;

namespace {

PcmView view(const StereoPcm &pcm, std::uint32_t channels = 2) {
    return {pcm.data(), framesPerTick * channels, sampleRate, channels};
}

bool silent(const StereoPcm &pcm) {
    return std::all_of(pcm.begin(), pcm.end(), [](auto sample) { return sample == 0; });
}

struct TestProcessor final : TickProcessor {
    std::size_t micCalls = 0;
    std::size_t renderCalls = 0;
    Quantum lastQuantum = 0;
    std::array<PeerHandle, maxPeers> lastPeers{};
    std::size_t lastCount = 0;
    bool micOk = true;
    bool renderOk = true;
    std::size_t extraStems = 0;

    bool processMic(std::int16_t *samples, std::uint32_t channels) noexcept override {
        ++micCalls;
        for (std::size_t i = 0; i < framesPerTick * channels; ++i) samples[i] /= 2;
        return micOk;
    }

    bool render(Quantum quantum, const PeerInput *peers, std::size_t count,
                StereoMix &mix) noexcept override {
        ++renderCalls;
        lastQuantum = quantum;
        lastCount = count;
        for (std::size_t p = 0; p < count; ++p) {
            lastPeers[p] = peers[p].peer;
            const auto &pcm = peers[p].pcm;
            if (pcm.samples == nullptr) {
                assert(pcm.channels == 0 && pcm.sampleCount == 0);
                continue;
            }
            StereoPcm stem;
            for (std::size_t i = 0; i < framesPerTick; ++i) {
                stem[2 * i] = pcm.samples[i * pcm.channels];
                stem[2 * i + 1] = pcm.samples[i * pcm.channels + pcm.channels - 1];
            }
            assert(mix.add(stem));
        }
        StereoPcm extra;
        extra.fill(1);
        for (std::size_t i = 0; i < extraStems; ++i) {
            assert(mix.add(extra) == (i < maxMixStems));
        }
        return renderOk;
    }
};

void validationAndTiming() {
    TestProcessor processor;
    AudioTick ticks(processor);
    const auto peer = ticks.addPeer(1);
    assert(peer && ticks.nextQuantum() == 0);
    StereoPcm pcm;
    pcm.fill(1200);
    const PcmView bad[] = {
        {},
        {nullptr, framesPerTick, sampleRate, 1},
        {pcm.data(), 0, sampleRate, 1},
        {pcm.data(), framesPerTick, 44100, 1},
        {pcm.data(), framesPerTick, sampleRate, 0},
        {pcm.data(), framesPerTick, sampleRate, 3},
        {pcm.data(), framesPerTick, sampleRate, 257},
        {pcm.data(), framesPerTick - 1, sampleRate, 1},
        {pcm.data(), pcm.size() - 1, sampleRate, 2},
        {pcm.data(), pcm.size() + 1, sampleRate, 2},
        {pcm.data(), std::numeric_limits<std::size_t>::max(), sampleRate, 2},
    };
    for (auto block : bad) {
        assert(ticks.submitMic(0, block) == SubmitResult::invalidPcm);
        assert(ticks.submitPeer(0, peer, block) == SubmitResult::invalidPcm);
    }
    assert(ticks.submitPeer(0, {}, view(pcm)) == SubmitResult::unknownPeer);
    assert(ticks.submitMic(1, view(pcm)) == SubmitResult::tooEarly);
    assert(ticks.submitPeer(1, peer, view(pcm)) == SubmitResult::tooEarly);
    assert(ticks.submitMic(0, view(pcm, 1)) == SubmitResult::accepted);
    assert(ticks.submitPeer(0, peer, view(pcm)) == SubmitResult::accepted);
    pcm.fill(9000);
    assert(ticks.submitMic(0, view(pcm)) == SubmitResult::duplicate);
    assert(ticks.submitPeer(0, peer, view(pcm)) == SubmitResult::duplicate);

    TickOutput output;
    ticks.tick(output);
    assert(output.quantum == 0 && ticks.nextQuantum() == 1);
    assert(processor.micCalls == 1 && processor.renderCalls == 1 && processor.lastQuantum == 0);
    assert(output.micChannels == 1 && output.playbackReady);
    for (std::size_t i = 0; i < pcm.size(); ++i) {
        assert(output.mic[i] == (i < framesPerTick ? 600 : 0));
        assert(output.playback[i] == 1200);
    }

    assert(ticks.submitMic(0, view(pcm)) == SubmitResult::late);
    assert(ticks.submitPeer(0, peer, view(pcm)) == SubmitResult::late);
    ticks.tick(output);
    assert(output.quantum == 1 && processor.lastQuantum == 1 && processor.renderCalls == 2);
    assert(processor.lastCount == 1 && processor.lastPeers[0] == peer);
    assert(processor.micCalls == 1 && output.micChannels == 0 && silent(output.mic));
    assert(output.playbackReady && silent(output.playback));

    assert(ticks.submitMic(2, view(pcm)) == SubmitResult::accepted);
    ticks.tick(output);
    assert(output.micChannels == 2 && output.mic.back() == 4500 && silent(output.playback));
}

void combinedMix() {
    TestProcessor processor;
    AudioTick ticks(processor);
    const auto third = ticks.addPeer(9);
    const auto first = ticks.addPeer(2);
    const auto second = ticks.addPeer(5);
    StereoPcm a, b, c;
    for (std::size_t i = 0; i < framesPerTick; ++i) {
        a[2 * i] = b[2 * i] = c[2 * i] = 30000;
        a[2 * i + 1] = b[2 * i + 1] = c[2 * i + 1] = -30000;
    }
    c[0] = -30000;
    c[1] = 30000;

    assert(ticks.submitPeer(0, second, view(b)) == SubmitResult::accepted);
    assert(ticks.submitPeer(0, third, view(c)) == SubmitResult::accepted);
    assert(ticks.submitPeer(0, first, view(a)) == SubmitResult::accepted);
    assert(processor.renderCalls == 0);
    TickOutput output;
    ticks.tick(output);
    assert(processor.renderCalls == 1 && processor.lastCount == 3);
    assert(processor.lastPeers[0] == first && processor.lastPeers[1] == second && processor.lastPeers[2] == third);
    assert(output.playbackReady && output.playback[0] == 30000 && output.playback[1] == -30000);
    for (std::size_t i = 1; i < framesPerTick; ++i) {
        assert(output.playback[2 * i] == std::numeric_limits<std::int16_t>::max());
        assert(output.playback[2 * i + 1] == std::numeric_limits<std::int16_t>::min());
    }
}

void removalAndCapacity() {
    TestProcessor processor;
    AudioTick ticks(processor);
    std::array<PeerHandle, maxPeers> peers;
    assert(!ticks.addPeer(0) && !ticks.addPeer(65537));
    for (std::size_t i = 0; i < peers.size(); ++i) {
        peers[i] = ticks.addPeer(i + 1);
        assert(peers[i]);
    }
    assert(!ticks.addPeer(65535));

    const auto old = peers.front();
    const auto survivor = peers.back();
    StereoPcm pcm;
    pcm.fill(700);
    assert(ticks.submitPeer(0, old, view(pcm)) == SubmitResult::accepted);
    assert(ticks.submitPeer(0, survivor, view(pcm, 1)) == SubmitResult::accepted);
    assert(ticks.removePeer(old) && !ticks.removePeer(old));
    assert(!ticks.addPeer(survivor.treId));
    const auto replacement = ticks.addPeer(old.treId);
    assert(replacement && !(replacement == old));
    assert(!ticks.removePeer(old));
    assert(ticks.submitPeer(0, old, view(pcm)) == SubmitResult::unknownPeer);
    TickOutput output;
    ticks.tick(output);
    assert(processor.lastCount == maxPeers && processor.lastPeers.front() == replacement);
    assert(output.playbackReady && output.playback.front() == 700 && output.playback.back() == 700);

    assert(ticks.submitPeer(1, old, view(pcm)) == SubmitResult::unknownPeer);
    assert(ticks.submitPeer(0, replacement, view(pcm)) == SubmitResult::late);
    assert(ticks.submitPeer(1, replacement, view(pcm)) == SubmitResult::accepted);
    assert(ticks.removePeer(survivor));
    const auto highest = ticks.addPeer(65535);
    assert(highest && highest.treId == 65535);
    ticks.tick(output);
    assert(processor.lastPeers.back() == highest && output.playbackReady && output.playback.front() == 700);
}

void failuresAreSilent() {
    StereoPcm pcm;
    pcm.fill(200);
    TickOutput output;
    AudioTick unbound;
    const auto unboundPeer = unbound.addPeer(17);
    assert(unbound.submitMic(0, view(pcm)) == SubmitResult::accepted);
    assert(unbound.submitPeer(0, unboundPeer, view(pcm)) == SubmitResult::accepted);
    output.mic = output.playback = pcm;
    unbound.tick(output);
    assert(!output.playbackReady && output.micChannels == 0 && silent(output.playback) && silent(output.mic));

    TestProcessor processor;
    AudioTick ticks(processor);
    const auto peer = ticks.addPeer(17);
    processor.micOk = false;
    assert(ticks.submitMic(0, view(pcm)) == SubmitResult::accepted);
    assert(ticks.submitPeer(0, peer, view(pcm)) == SubmitResult::accepted);
    ticks.tick(output);
    assert(output.micChannels == 0 && silent(output.mic));
    assert(output.playbackReady && output.playback.front() == 200);

    processor.micOk = true;
    processor.renderOk = false;
    assert(ticks.submitMic(1, view(pcm, 1)) == SubmitResult::accepted);
    assert(ticks.submitPeer(1, peer, view(pcm)) == SubmitResult::accepted);
    ticks.tick(output);
    assert(output.micChannels == 1 && output.mic.front() == 100);
    assert(!output.playbackReady && silent(output.playback));

    assert(ticks.removePeer(peer));
    processor.renderOk = true;
    processor.extraStems = maxMixStems;
    ticks.tick(output);
    assert(processor.lastCount == 0 && output.playbackReady && output.playback.back() == maxMixStems);
    processor.extraStems = maxMixStems + 1;
    ticks.tick(output);
    assert(!output.playbackReady && silent(output.playback));
    processor.extraStems = 0;
    ticks.tick(output);
    assert(output.playbackReady && silent(output.playback));
}

} // namespace

int main() {
    validationAndTiming();
    combinedMix();
    removalAndCapacity();
    failuresAreSilent();
    std::puts("audio_tick_test: passed");
}
