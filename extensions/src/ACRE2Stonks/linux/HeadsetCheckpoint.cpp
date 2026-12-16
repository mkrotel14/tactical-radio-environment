#include "HeadsetCheckpoint.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <utility>

namespace stonks_rr::linux_audio {
namespace {

// CTextMessage uses the first colon, then comma-separated fields. One trailing
// comma terminates the last field; interior empty fields are not skipped.
struct Args {
    std::string_view remaining;

    std::string_view take() noexcept {
        const auto comma = remaining.find(',');
        const auto field = remaining.substr(0, comma);
        remaining.remove_prefix(comma == std::string_view::npos ? remaining.size() : comma + 1);
        return field;
    }

    bool done() const noexcept { return remaining.empty(); }
};

bool uintArg(std::string_view field, unsigned &value) noexcept {
    if (field.empty()) return false;
    const auto end = field.data() + field.size();
    const auto result = std::from_chars(field.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end;
}

template <typename Float>
bool realArg(std::string_view field, Float &value) noexcept {
    if (field.empty()) return false;
    const auto end = field.data() + field.size();
    const auto result = std::from_chars(field.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end && std::isfinite(value);
}

bool flagArg(std::string_view field, bool &value) noexcept {
    if (field == "0") { value = false; return true; }
    if (field == "1") { value = true; return true; }
    return false;
}

std::int16_t scaledPcm(float sample, float gain) noexcept {
    return static_cast<std::int16_t>(std::clamp(sample * gain, -32768.0f, 32767.0f));
}

} // namespace

HeadsetCheckpoint::HeadsetCheckpoint(std::uint16_t authorizedTreId) noexcept : authorizedId_(authorizedTreId) {}

PeerHandle HeadsetCheckpoint::startSpeaking() noexcept {
    if (!speaker_ && authorizedId_ != 0) {
        speaker_ = tick_.addPeer(authorizedId_);
        startedAt_ = nextQuantum();
    }
    return speaker_;
}

bool HeadsetCheckpoint::stopSpeaking(PeerHandle speaker) noexcept {
    if (!speaker || !(speaker == speaker_) || !tick_.removePeer(speaker)) return false;
    speaker_ = {};
    clearRoute();
    return true;
}

void HeadsetCheckpoint::retire() noexcept {
    stopSpeaking(speaker_);
    authorizedId_ = 0;
}

void HeadsetCheckpoint::clearRoute() noexcept {
    if (route_) voice_.reset();
    route_.reset();
    previousGain_ = 1.0f;
    pendingRenderable_ = false;
}

void HeadsetCheckpoint::expireRoute(Quantum quantum) noexcept {
    if (route_ && quantum - route_->observedAt >= routeLifetime) clearRoute();
}

bool HeadsetCheckpoint::renderEnabled() const noexcept {
    return !muted_ && !overridden_ && enhanced_ && premixGain_ > 0.0f && postmixGain_ > 0.0f;
}

GameRpcResult HeadsetCheckpoint::applyGameRpc(std::string_view payload, Quantum observedAt, PeerHandle speaker) noexcept {
    using Result = GameRpcResult;
    if (authorizedId_ == 0) return Result::ignored;
    const auto now = nextQuantum();
    expireRoute(now);

    const auto colon = payload.substr(0, 32).find(':');
    const auto name = payload.substr(0, colon);
    const bool speakingData = name == "updateSpeakingData";
    if (!speakingData && name != "setMuted" && name != "setSoundSystemMasterOverride" && name != "setSetting") {
        return Result::ignored;
    }
    if (observedAt < lastRpcAt_ || observedAt > now) return Result::ignored;
    if (speakingData && (!speaker || !(speaker == speaker_) || observedAt < startedAt_ ||
                         now - observedAt >= routeLifetime)) {
        return Result::ignored;
    }

    const auto invalid = [&]() {
        if (speakingData) clearRoute();
        else retire(); // A malformed control might have been a mute or master override.
        return Result::invalid;
    };
    if (payload.size() > maxRpcBytes || colon == std::string_view::npos) return invalid();
    if (payload.back() == '\0') payload.remove_suffix(1);
    for (unsigned char ch : payload) {
        if (ch < 0x20 || ch > 0x7e) return invalid();
    }
    Args args{payload.substr(colon + 1)};

    if (speakingData) {
        const auto mode = args.take();
        unsigned id;
        if (!uintArg(args.take(), id) || id == 0 || id > UINT16_MAX) return invalid();
        if (id != authorizedId_) return Result::ignored;
        lastRpcAt_ = observedAt;
        const auto suppress = [&]() { clearRoute(); return Result::suppressed; };

        bool babel;
        if (!flagArg(args.take(), babel)) return invalid();
        // The same peer can have direct and radio updates in a game pass.
        // Don't retain an earlier route on a newer unsupported update.
        if (mode != "r" || babel) return suppress();
        unsigned count;
        if (!uintArg(args.take(), count)) return invalid();
        if (count != 1) return suppress();

        float gain, quality, x, y, z, occlusion;
        double packed;
        bool loudspeaker;
        if (!realArg(args.take(), gain) || !realArg(args.take(), quality) || !realArg(args.take(), packed) ||
            !flagArg(args.take(), loudspeaker) || !realArg(args.take(), x) || !realArg(args.take(), y) ||
            !realArg(args.take(), z) || !realArg(args.take(), occlusion) || !args.done() ||
            gain < 0.0f || gain > 1.0f || quality < 0.0f || quality > 1.0f || packed < 0.0 || packed > 8191.0) {
            return invalid();
        }
        const auto setup = tre::dsp::unpackRadioSetup(static_cast<float>(packed));
        // The stock decoder substitutes generic models on unknown values. That
        // would make a newer or malformed link sound like a supported one.
        if (tre::dsp::packRadioSetup(setup) != packed) return invalid();
        if (loudspeaker || x != 0.0f || y != 0.0f || z != 0.0f || occlusion != 1.0f ||
            gain <= 0.001f || quality == 0.0f || !renderEnabled()) {
            return suppress();
        }
        route_ = Route{observedAt, gain, quality, setup};
        return Result::applied;
    }

    const auto change = [this](auto &setting, auto value) {
        if (setting != value) clearRoute();
        setting = value;
    };
    if (name == "setMuted") {
        // Validate the whole batch before applying any state. CTextMessage has
        // 1024 parameter slots, including pairs for clients we don't render.
        bool muted = muted_;
        bool sawMute = false;
        unsigned pairs = 0;
        do {
            unsigned id;
            bool value;
            if (++pairs > 512 || !uintArg(args.take(), id) || id == 0 || id > UINT16_MAX ||
                !flagArg(args.take(), value)) return invalid();
            if (id == authorizedId_) {
                muted = value;
                sawMute |= value;
            }
        } while (!args.done());
        if (sawMute) clearRoute();
        change(muted_, muted);
    } else if (name == "setSoundSystemMasterOverride") {
        bool value;
        if (!flagArg(args.take(), value) || !args.done()) return invalid();
        change(overridden_, value);
    } else {
        const auto setting = args.take();
        if (setting.empty()) return invalid();
        if (setting == "disableEnhancedAudio" || setting == "disableRadioNoise") {
            bool enabled; // These two setting names carry the *enabled* flag in stock SQF.
            if (!flagArg(args.take(), enabled) || !args.done()) return invalid();
            if (setting == "disableEnhancedAudio") change(enhanced_, enabled);
            else change(noise_, enabled);
        } else if (setting == "premixGlobalVolume" || setting == "globalVolume") {
            float gain;
            if (!realArg(args.take(), gain) || !args.done() || gain < 0.0f || gain > 3.0f) return invalid();
            gain = std::round(gain * 100.0f) / 100.0f;
            if (setting == "premixGlobalVolume") change(premixGain_, gain);
            else change(postmixGain_, gain);
        } else {
            return Result::ignored;
        }
    }
    lastRpcAt_ = observedAt;
    return renderEnabled() ? Result::applied : Result::suppressed;
}

SubmitResult HeadsetCheckpoint::submitPeer(Quantum quantum, PeerHandle speaker, PcmView pcm) noexcept {
    if (pcm.channels != 1) return SubmitResult::invalidPcm;
    expireRoute(nextQuantum());
    const auto result = tick_.submitPeer(quantum, speaker, pcm);
    if (result == SubmitResult::accepted) pendingRenderable_ = route_.has_value();
    return result;
}

bool HeadsetCheckpoint::render(Quantum quantum, const PeerInput *peers, std::size_t peerCount, StereoMix &mix) noexcept {
    expireRoute(quantum);
    const bool pending = std::exchange(pendingRenderable_, false);
    if (!route_ || !pending || !renderEnabled() || peerCount != 1 || !(peers[0].peer == speaker_) ||
        peers[0].pcm.samples == nullptr) return false;

    std::array<float, framesPerTick> mono;
    for (std::size_t i = 0; i < framesPerTick; ++i) {
        mono[i] = scaledPcm(peers[0].pcm.samples[i], premixGain_) * (1.0f / 32768.0f);
    }
    voice_.process(mono.data(), static_cast<int>(mono.size()), route_->quality, route_->setup, noise_, false);

    // Same ordering as FilterRadio -> VolumeEffect, then the engine's global
    // output gain. Centered dual mono is the checkpoint's explicit layout.
    StereoPcm stem;
    const float delta = route_->gain - previousGain_;
    for (std::size_t i = 0; i < framesPerTick; ++i) {
        const auto pcm = tre::dsp::toShort(std::clamp(mono[i], -1.0f, 1.0f) * 32767.0f);
        const float gain = previousGain_ + delta * (static_cast<float>(i) / framesPerTick);
        stem[2 * i] = stem[2 * i + 1] = scaledPcm(scaledPcm(pcm, gain), postmixGain_);
    }
    previousGain_ = route_->gain;
    return mix.add(stem);
}

} // namespace stonks_rr::linux_audio
