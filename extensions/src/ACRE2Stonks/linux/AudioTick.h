#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace stonks_rr::linux_audio {

inline constexpr std::uint32_t sampleRate = 48000;
inline constexpr std::size_t framesPerTick = 480; // 10 ms
inline constexpr std::size_t maxPeers = 32;
inline constexpr std::size_t maxMixStems = 128;
using Quantum = std::uint64_t;
using StereoPcm = std::array<std::int16_t, framesPerTick * 2>;

struct PcmView {
    const std::int16_t *samples = nullptr;
    std::size_t sampleCount = 0; // scalar samples, not frames
    std::uint32_t rate = sampleRate;
    std::uint32_t channels = 0; // mono or interleaved L/R
};

struct PeerHandle {
    std::uint16_t treId = 0;
    std::uint64_t generation = 0;

    explicit operator bool() const noexcept { return treId != 0 && generation != 0; }
    bool operator==(PeerHandle other) const noexcept {
        return treId == other.treId && generation == other.generation;
    }
};

struct PeerInput {
    PeerHandle peer;
    PcmView pcm; // empty when this active peer has no PCM for the tick
};

enum class SubmitResult { accepted, invalidPcm, unknownPeer, late, tooEarly, duplicate };

class StereoMix {
public:
    // Add a processed, full-quantum stereo stem. The tick fails closed if the cap is exceeded.
    bool add(const StereoPcm &stem) noexcept;

private:
    friend class AudioTick;
    StereoMix() noexcept = default;
    StereoMix(const StereoMix &) = delete;
    StereoMix &operator=(const StereoMix &) = delete;

    std::array<std::int32_t, framesPerTick * 2> sum_{};
    std::size_t stems_ = 0;
    bool overflowed_ = false;
};

class TickProcessor {
public:
    virtual ~TickProcessor() = default;

    // Called only for present mic PCM. Edit in place; false suppresses the block.
    virtual bool processMic(std::int16_t *samples, std::uint32_t channels) noexcept = 0;

    // Called once per tick, even without input. Peers are the full active set, sorted by TRE ID.
    // Key state by the full handle, and discard peer-specific state no longer in this set.
    // Views and mix are borrowed only for this call. False suppresses the entire playback block.
    virtual bool render(Quantum quantum, const PeerInput *peers, std::size_t peerCount,
                        StereoMix &mix) noexcept = 0;
};

struct TickOutput {
    Quantum quantum = 0;
    bool playbackReady = false;
    StereoPcm playback{};
    std::uint32_t micChannels = 0; // zero: no publishable mic; otherwise read framesPerTick * micChannels samples
    StereoPcm mic{}; // capacity for mono or interleaved stereo
};

// One instance per session. All operations belong to one audio owner; no concurrent or reentrant calls.
// The boundary itself uses fixed storage and does no blocking I/O, locking, or heap allocation.
class AudioTick {
public:
    AudioTick() noexcept = default; // unbound: silence, no mic output
    explicit AudioTick(TickProcessor &processor) noexcept : processor_(&processor) {}
    AudioTick(const AudioTick &) = delete;
    AudioTick &operator=(const AudioTick &) = delete;

    Quantum nextQuantum() const noexcept { return next_; }
    PeerHandle addPeer(std::uint32_t treId) noexcept; // only for host-authorized peers; invalid on failure
    bool removePeer(PeerHandle peer) noexcept;

    // Copy one exact block for the open quantum. First valid block per input wins.
    SubmitResult submitMic(Quantum quantum, PcmView pcm) noexcept;
    SubmitResult submitPeer(Quantum quantum, PeerHandle peer, PcmView pcm) noexcept;

    // Close the open quantum, consume its inputs and overwrite output. The processor must outlive this instance.
    void tick(TickOutput &output) noexcept;

private:
    struct Pending {
        StereoPcm samples{};
        std::uint32_t channels = 0;
    };

    struct PeerSlot {
        PeerHandle peer;
        Pending pending;
    };

    PeerSlot *findPeer(PeerHandle peer) noexcept;
    SubmitResult submit(Quantum quantum, PcmView pcm, Pending &pending) noexcept;

    TickProcessor *processor_ = nullptr;
    Quantum next_ = 0;
    std::uint64_t generation_ = 0;
    Pending mic_;
    std::array<PeerSlot, maxPeers> peers_{};
};

} // namespace stonks_rr::linux_audio
