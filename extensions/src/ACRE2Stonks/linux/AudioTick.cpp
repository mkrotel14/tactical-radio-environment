#include "AudioTick.h"

#include <algorithm>
#include <limits>

namespace stonks_rr::linux_audio {

bool StereoMix::add(const StereoPcm &stem) noexcept {
    if (stems_ == maxMixStems) {
        overflowed_ = true;
        return false;
    }
    static_assert(maxMixStems <= std::numeric_limits<std::int32_t>::max() / 32768);
    for (std::size_t i = 0; i < sum_.size(); ++i) {
        sum_[i] += stem[i];
    }
    ++stems_;
    return true;
}

PeerHandle AudioTick::addPeer(std::uint32_t treId) noexcept {
    if (treId == 0 || treId > std::numeric_limits<std::uint16_t>::max() ||
        generation_ == std::numeric_limits<std::uint64_t>::max()) {
        return {};
    }
    PeerSlot *free = nullptr;
    for (auto &slot : peers_) {
        if (slot.peer.treId == treId) return {};
        if (!slot.peer && free == nullptr) free = &slot;
    }
    if (free == nullptr) return {};
    free->peer = {static_cast<std::uint16_t>(treId), ++generation_};
    return free->peer;
}

AudioTick::PeerSlot *AudioTick::findPeer(PeerHandle peer) noexcept {
    if (!peer) return nullptr;
    for (auto &slot : peers_) {
        if (slot.peer == peer) return &slot;
    }
    return nullptr;
}

bool AudioTick::removePeer(PeerHandle peer) noexcept {
    auto *slot = findPeer(peer);
    if (slot == nullptr) return false;
    slot->peer = {};
    slot->pending.channels = 0;
    return true;
}

SubmitResult AudioTick::submit(Quantum quantum, PcmView pcm, Pending &pending) noexcept {
    if (pcm.samples == nullptr || pcm.rate != sampleRate ||
        (pcm.channels != 1 && pcm.channels != 2) ||
        pcm.sampleCount != framesPerTick * pcm.channels) {
        return SubmitResult::invalidPcm;
    }
    if (quantum < next_) return SubmitResult::late;
    if (quantum > next_) return SubmitResult::tooEarly;
    if (pending.channels != 0) return SubmitResult::duplicate;
    std::copy_n(pcm.samples, pcm.sampleCount, pending.samples.begin());
    pending.channels = pcm.channels;
    return SubmitResult::accepted;
}

SubmitResult AudioTick::submitMic(Quantum quantum, PcmView pcm) noexcept {
    return submit(quantum, pcm, mic_);
}

SubmitResult AudioTick::submitPeer(Quantum quantum, PeerHandle peer, PcmView pcm) noexcept {
    auto *slot = findPeer(peer);
    if (slot == nullptr) return SubmitResult::unknownPeer;
    return submit(quantum, pcm, slot->pending);
}

void AudioTick::tick(TickOutput &output) noexcept {
    output = {};
    output.quantum = next_++;

    const auto micChannels = mic_.channels;
    mic_.channels = 0;
    if (micChannels != 0 && processor_ != nullptr &&
        processor_->processMic(mic_.samples.data(), micChannels)) {
        std::copy_n(mic_.samples.begin(), framesPerTick * micChannels, output.mic.begin());
        output.micChannels = micChannels;
    }

    std::array<PeerInput, maxPeers> inputs;
    std::size_t count = 0;
    for (auto &slot : peers_) {
        if (!slot.peer) continue;
        const auto channels = slot.pending.channels;
        inputs[count++] = {slot.peer, channels == 0 ? PcmView{} : PcmView{
            slot.pending.samples.data(), framesPerTick * channels, sampleRate, channels}};
        slot.pending.channels = 0;
    }
    if (processor_ == nullptr) return;

    std::sort(inputs.begin(), inputs.begin() + count, [](const PeerInput &a, const PeerInput &b) {
        return a.peer.treId < b.peer.treId;
    });
    StereoMix mix;
    if (!processor_->render(output.quantum, inputs.data(), count, mix) || mix.overflowed_) return;

    constexpr std::int32_t low = std::numeric_limits<std::int16_t>::min();
    constexpr std::int32_t high = std::numeric_limits<std::int16_t>::max();
    for (std::size_t i = 0; i < output.playback.size(); ++i) {
        output.playback[i] = static_cast<std::int16_t>(std::clamp(mix.sum_[i], low, high));
    }
    output.playbackReady = true;
}

} // namespace stonks_rr::linux_audio
