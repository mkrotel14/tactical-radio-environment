#include "HeadsetCheckpoint.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <iterator>
#include <string>
#include <utility>

using namespace stonks_rr::linux_audio;
using namespace std::string_view_literals;
using tre::dsp::RadioModel;
using tre::dsp::RadioProfile;
using tre::dsp::RadioSetup;
using tre::dsp::RadioVoice;
using Result = GameRpcResult;

namespace {

constexpr std::uint16_t id = 27;
// Synthetic payloads in fnc_speaking.sqf's stock wire layout. The wired model
// is only a deterministic DSP oracle; the FM test uses a stock PRC-77 link.
constexpr RadioSetup wired{RadioProfile::analog, RadioModel::intercom, RadioModel::intercom, RadioModel::intercom};
constexpr std::string_view good = "updateSpeakingData:r,27,0,1,0.42,0.73,4914,0,0,0,0,1,";

struct Fixture {
    HeadsetCheckpoint checkpoint{id};
    PeerHandle speaker = checkpoint.startSpeaking();
    std::array<std::int16_t, framesPerTick> source{};

    Fixture() {
        for (std::size_t i = 0; i < source.size(); ++i) {
            source[i] = static_cast<std::int16_t>((static_cast<int>(i % 109) - 54) * 541);
        }
    }

    Result rpc(std::string_view text = good) {
        return checkpoint.applyGameRpc(text, checkpoint.nextQuantum(), speaker);
    }

    SubmitResult stage() {
        return checkpoint.submitPeer(checkpoint.nextQuantum(), speaker, {source.data(), source.size(), sampleRate, 1});
    }

    TickOutput tick(bool audible = false) {
        TickOutput out;
        out.playback.fill(23);
        out.mic.fill(42);
        out.playbackReady = true;
        out.micChannels = 2;
        const auto quantum = checkpoint.nextQuantum();
        checkpoint.tick(out);
        assert(out.quantum == quantum && out.playbackReady == audible);
        assert(out.micChannels == 0 && std::all_of(out.mic.begin(), out.mic.end(), [](auto v) { return v == 0; }));
        if (!audible) {
            assert(std::all_of(out.playback.begin(), out.playback.end(), [](auto v) { return v == 0; }));
        } else {
            assert(std::any_of(out.playback.begin(), out.playback.end(), [](auto v) { return v != 0; }));
        }
        return out;
    }
};

void gainAndPersistentDspMatchReference() {
    Fixture f;
    assert(tre::dsp::packRadioSetup(wired) == 4914);
    assert(f.rpc("setSetting:premixGlobalVolume,1.503,") == Result::applied);
    assert(f.rpc("setSetting:globalVolume,1.249,") == Result::applied);
    assert(f.rpc("setSetting:disableRadioNoise,0,") == Result::applied);
    RadioVoice reference;
    float previousGain = 1.0f;
    const std::string_view updates[] = {
        good, "updateSpeakingData:r,27,0,1,0.17,0.73,4914.0,0,0,0,0,1",
        "updateSpeakingData:r,27,0,1,8.8e-1,0.73,4914,0,0,0,0,1,\0"sv
    };
    const float gains[] = {0.42f, 0.17f, 0.88f};
    const auto clip = [](float v) { return static_cast<std::int16_t>(std::clamp(v, -32768.0f, 32767.0f)); };
    for (std::size_t block = 0; block < std::size(updates); ++block) {
        assert(f.rpc(updates[block]) == Result::applied);
        assert(f.stage() == SubmitResult::accepted);
        const auto rendered = f.tick(true);
        std::array<float, framesPerTick> expected{};
        for (std::size_t i = 0; i < expected.size(); ++i) {
            expected[i] = clip(f.source[i] * 1.50f) / 32768.0f;
        }
        reference.process(expected.data(), static_cast<int>(expected.size()), 0.73f, wired, false, false);
        bool differsFromDry = false;
        for (std::size_t i = 0; i < expected.size(); ++i) {
            const auto pcm = tre::dsp::toShort(std::clamp(expected[i], -1.0f, 1.0f) * 32767.0f);
            const auto ramp = previousGain + (gains[block] - previousGain) * (static_cast<float>(i) / expected.size());
            const auto sample = clip(clip(pcm * ramp) * 1.25f);
            assert(rendered.playback[2 * i] == sample && rendered.playback[2 * i + 1] == sample);
            differsFromDry |= sample != f.source[i];
        }
        assert(differsFromDry);
        previousGain = gains[block];
    }
    f.tick(); // Missing PCM is not replayed, even with a fresh route.
}

void fmQualityControlsReceiverNoise() {
    const auto energy = [](std::string_view update) {
        Fixture f;
        f.source.fill(0); // Isolate link noise from the input AGC and output limiter.
        assert(f.rpc(update) == Result::applied);
        assert(f.stage() == SubmitResult::accepted);
        const auto out = f.tick(true);
        double energy = 0.0;
        for (auto sample : out.playback) energy += static_cast<double>(sample) * sample;
        return energy;
    };
    // An analog PRC-77 transmitting and receiving: 2*5 + 32*5 + 512*5.
    const auto strong = energy("updateSpeakingData:r,27,0,1,0.8,1,2730,0,0,0,0,1,");
    const auto weak = energy("updateSpeakingData:r,27,0,1,0.8,0.01,2730,0,0,0,0,1,");
    assert(weak > strong * 2.0);
}

void onlyCurrentRouteCanRender() {
    Fixture f;
    assert(f.checkpoint.applyGameRpc(good, 0) == Result::ignored);
    assert(f.stage() == SubmitResult::accepted);
    assert(f.rpc() == Result::applied);
    f.tick(); // A staged block must not be retroactively authorized.
    assert(f.stage() == SubmitResult::accepted);
    assert(f.rpc("updateSpeakingData:m,12,0,") == Result::ignored);
    assert(f.rpc("ext_remoteStartSpeaking:27,0,1:2,1,radio,") == Result::ignored);
    f.tick(true);

    const std::string_view suppressed[] = {
        "updateSpeakingData:m,27,0,", "updateSpeakingData:d,27,0,0.5,1,2,3,0,1,0,",
        "updateSpeakingData:i,27,0,0.5,1,2,3,0,1,0,", "updateSpeakingData:z,27,0,",
        "updateSpeakingData:s,27,0,0.9,", "updateSpeakingData:g,27,0,0.9,",
        "updateSpeakingData:r,27,1,1,0.4,0.9,0,0,0,0,0,1,", // Babel
        "updateSpeakingData:r,27,0,0,", // zero routes
        "updateSpeakingData:r,27,0,2,0.4,1,0,0,0,0,0,1,0.4,1,0,0,0,0,0,1,",
        "updateSpeakingData:r,27,0,1,0.4,0.9,0,1,0,0,0,1,", // loudspeaker
        "updateSpeakingData:r,27,0,1,0.4,0.9,0,0,-2,0,0,1,", // headset ear selection
        "updateSpeakingData:r,27,0,1,0.001,0.9,0,0,0,0,0,1,",
        "updateSpeakingData:r,27,0,1,0.4,0,0,0,0,0,0,1,",
    };
    for (auto text : suppressed) {
        assert(f.rpc() == Result::applied);
        assert(f.stage() == SubmitResult::accepted);
        assert(f.rpc(text) == Result::suppressed);
        assert(f.rpc() == Result::applied);
        f.tick(); // Even a fresh update cannot revive pre-revocation PCM.
    }

    const std::string_view malformed[] = {
        "updateSpeakingData", "updateSpeakingData:r,65563,0,1,0.4,0.9,0,0,0,0,0,1,",
        "updateSpeakingData:r,27,0,1,0.4,0.9,0,0,0,0,0,", // missing occlusion
        "updateSpeakingData:r,27,0,1,0.4,0.9,0,0,0,0,0,1,,",
        "updateSpeakingData:r,27,0,1,nan,0.9,0,0,0,0,0,1,",
        "updateSpeakingData:r,27,0,1,0.4,inf,0,0,0,0,0,1,",
        "updateSpeakingData:r,27,0,1,0.4,0.9x,0,0,0,0,0,1,",
        "updateSpeakingData:r,27,0,1,0.4,0.9,22,0,0,0,0,1,", // unknown transmitter model
        "updateSpeakingData:r,27,0,1,0.4,0.9,1.5,0,0,0,0,1,",
        "updateSpeakingData:r,27,0,1,0.4,0.9,0,0,0,0,0,1,\0extra"sv,
    };
    for (auto text : malformed) {
        assert(f.rpc() == Result::applied);
        assert(f.stage() == SubmitResult::accepted);
        assert(f.rpc(text) == Result::invalid);
        f.tick();
    }
    assert(f.rpc() == Result::applied);
    assert(f.stage() == SubmitResult::accepted);
    const std::string oversized = "updateSpeakingData:" + std::string(HeadsetCheckpoint::maxRpcBytes, 'a');
    assert(f.rpc(oversized) == Result::invalid);
    f.tick();
    for (auto text : {"updateSpeakingData:r,27,0,1,0.4,0.9,0,0,0,0,0,1,",
                      "updateSpeakingData:r,27,0,1,0.4,0.9,1,0,0,0,0,1,"}) {
        assert(f.rpc(text) == Result::applied); // legacy generic analog/digital packed values
    }
}

void expiryAndTalkspurtLifecycle() {
    Fixture f;
    assert(f.rpc() == Result::applied);
    for (Quantum q = 0; q < HeadsetCheckpoint::routeLifetime; ++q) {
        assert(f.stage() == SubmitResult::accepted);
        f.tick(true);
    }
    assert(f.checkpoint.applyGameRpc(good, 0, f.speaker) == Result::ignored);
    assert(f.stage() == SubmitResult::accepted);
    f.tick();
    const auto now = f.checkpoint.nextQuantum();
    assert(f.checkpoint.applyGameRpc(good, now + 1, f.speaker) == Result::ignored);
    assert(f.checkpoint.applyGameRpc(good, now - 4, f.speaker) == Result::applied);
    assert(f.checkpoint.applyGameRpc("updateSpeakingData:m,27,0,", now - 5, f.speaker) == Result::ignored);
    assert(f.stage() == SubmitResult::accepted);
    f.tick(true);

    const auto old = f.speaker;
    assert(f.stage() == SubmitResult::accepted);
    assert(f.checkpoint.stopSpeaking(old));
    f.speaker = f.checkpoint.startSpeaking();
    assert(f.speaker && f.speaker.treId == old.treId && !(f.speaker == old));
    assert(f.checkpoint.startSpeaking() == f.speaker);
    assert(!f.checkpoint.stopSpeaking(old));
    assert(f.checkpoint.applyGameRpc(good, f.checkpoint.nextQuantum(), old) == Result::ignored);
    assert(f.checkpoint.applyGameRpc(good, f.checkpoint.nextQuantum() - 1, f.speaker) == Result::ignored);
    assert(f.checkpoint.submitPeer(f.checkpoint.nextQuantum(), old, {f.source.data(), f.source.size(), sampleRate, 1}) ==
           SubmitResult::unknownPeer);
    f.tick();
    assert(f.rpc() == Result::applied);
    assert(f.stage() == SubmitResult::accepted);
    f.checkpoint.retire();
    f.tick();
    assert(!f.checkpoint.startSpeaking() && f.rpc() == Result::ignored);
    assert(f.stage() == SubmitResult::unknownPeer);
    assert(!HeadsetCheckpoint(0).startSpeaking());

    Fixture delayed;
    while (delayed.checkpoint.nextQuantum() < HeadsetCheckpoint::routeLifetime - 1) delayed.tick();
    assert(delayed.checkpoint.applyGameRpc(good, 0, delayed.speaker) == Result::applied);
    assert(delayed.stage() == SubmitResult::accepted);
    delayed.tick(true);
    assert(delayed.stage() == SubmitResult::accepted);
    delayed.tick(); // The old observation gets one tick, not a fresh 250 ms on dequeue.
}

void gameGatesRequireFreshRoute() {
    Fixture f;
    const std::pair<std::string_view, std::string_view> changes[] = {
        {"setMuted:39,0,27,1,12,0,", "setMuted:27,0,"},
        {"setSoundSystemMasterOverride:1,", "setSoundSystemMasterOverride:0,"},
        {"setSetting:disableEnhancedAudio,0,", "setSetting:disableEnhancedAudio,1,"},
        {"setSetting:globalVolume,0,", "setSetting:globalVolume,1,"},
    };
    for (const auto &[disable, enable] : changes) {
        assert(f.rpc() == Result::applied && f.stage() == SubmitResult::accepted);
        assert(f.rpc(disable) == Result::suppressed);
        assert(f.rpc() == Result::suppressed); // route update can't unmute us implicitly
        f.tick();
        assert(f.rpc(enable) == Result::applied);
        assert(f.stage() == SubmitResult::accepted);
        f.tick();
        assert(f.rpc() == Result::applied);
        assert(f.stage() == SubmitResult::accepted);
        f.tick(true);
    }
    assert(f.stage() == SubmitResult::accepted);
    assert(f.rpc("setMuted:27,1,27,0,") == Result::applied);
    assert(f.rpc() == Result::applied);
    f.tick();
    assert(f.rpc("setMuted:27,0,12,") == Result::invalid);
    assert(!f.checkpoint.startSpeaking());
    f.tick();
}

} // namespace

int main() {
    gainAndPersistentDspMatchReference();
    fmQualityControlsReceiverNoise();
    onlyCurrentRouteCanRender();
    expiryAndTalkspurtLifecycle();
    gameGatesRequireFreshRoute();
    std::puts("headset_checkpoint_test: passed (stock RPC shape, native DSP reference, fail-closed lifecycle)");
}
