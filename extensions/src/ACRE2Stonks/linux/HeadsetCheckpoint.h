#pragma once

#include "AudioTick.h"
#include "RadioVoice.h"

#include <optional>
#include <string_view>

namespace stonks_rr::linux_audio {

enum class GameRpcResult { ignored, applied, suppressed, invalid };

// In-process replay checkpoint, not a game endpoint or a room/session gate.
// All calls are serialized on the audio owner. One authorized nonzero TRE ID
// and one game connection lifetime per instance; retire it on either loss.
class HeadsetCheckpoint final : private TickProcessor {
public:
    static constexpr Quantum routeLifetime = 25; // 250 ms at the 10 ms tick cadence
    static constexpr std::size_t maxRpcBytes = 16 * 1024;

    explicit HeadsetCheckpoint(std::uint16_t authorizedTreId) noexcept;
    HeadsetCheckpoint(const HeadsetCheckpoint &) = delete;
    HeadsetCheckpoint &operator=(const HeadsetCheckpoint &) = delete;

    // These are trusted speaking lifecycle events, never inferred from RPC or
    // PCM. Stop drops staged PCM and retires the handle, even for the same ID.
    PeerHandle startSpeaking() noexcept;
    bool stopSpeaking(PeerHandle speaker) noexcept;
    void retire() noexcept;

    Quantum nextQuantum() const noexcept { return tick_.nextQuantum(); }

    // One deframed game->host payload (not a LiveKit RemoteCommand). Stamp it
    // before queuing with the local audio-clock observation and talkspurt
    // handle. Apply FIFO within a quantum. Session settings/mutes do not need
    // a handle. No RPC can create a speaker or change the authorized ID.
    GameRpcResult applyGameRpc(std::string_view payload, Quantum observedAt, PeerHandle speaker = {}) noexcept;

    // Mono only. Submit after applying the route for this quantum. Accepted
    // means staged, not necessarily audible (e.g. while a route is absent).
    SubmitResult submitPeer(Quantum quantum, PeerHandle speaker, PcmView pcm) noexcept;
    void tick(TickOutput &output) noexcept { tick_.tick(output); }

private:
    struct Route {
        Quantum observedAt;
        float gain;
        float quality;
        tre::dsp::RadioSetup setup;
    };

    void clearRoute() noexcept;
    void expireRoute(Quantum quantum) noexcept;
    bool renderEnabled() const noexcept;
    bool processMic(std::int16_t *, std::uint32_t) noexcept override { return false; }
    bool render(Quantum quantum, const PeerInput *peers, std::size_t peerCount, StereoMix &mix) noexcept override;

    std::uint16_t authorizedId_;
    PeerHandle speaker_{};
    Quantum startedAt_ = 0;
    Quantum lastRpcAt_ = 0;
    bool muted_ = false;
    bool overridden_ = false;
    bool enhanced_ = true;
    bool noise_ = true;
    float premixGain_ = 1.0f;
    float postmixGain_ = 1.0f;
    bool pendingRenderable_ = false;
    float previousGain_ = 1.0f;
    std::optional<Route> route_;
    tre::dsp::RadioVoice voice_;
    AudioTick tick_{*this};
};

} // namespace stonks_rr::linux_audio
