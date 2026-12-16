#pragma once

#include "IClient.h"
#include <algorithm>
#include <list>
#include <string>
#include <unordered_set>
#include <vector>

namespace stonks_rr {

// Host-facing IClient implementation. Stonks owns the actual microphone and
// playback devices; this adapter only tracks TRE mute/PTT and room state.
class StonksClient final : public IClient {
public:
    acre::Result initialize() override {
        state_ = acre::State::ready;
        return acre::Result::ok;
    }

    acre::Result setMuted(acre::id_t id, bool muted) override {
        if (id == 0 || id > 65535) return acre::Result::invalidPlayer;
        if (muted) muted_.insert(id);
        else muted_.erase(id);
        return acre::Result::ok;
    }

    acre::Result setMuted(std::list<acre::id_t> ids, bool muted) override {
        for (auto id : ids) {
            if (setMuted(id, muted) != acre::Result::ok) return acre::Result::invalidPlayer;
        }
        return acre::Result::ok;
    }

    // IClient's Result return is a legacy API, not a boolean query.
    acre::Result getMuted(acre::id_t id) override {
        return muted_.count(id) ? acre::Result::ok : acre::Result::notFound;
    }

    acre::Result stop() override {
        state_ = acre::State::stopped;
        return acre::Result::ok;
    }
    acre::Result start(acre::id_t id) override {
        if (id == 0 || id > 65535) return acre::Result::invalidPlayer;
        state_ = acre::State::running;
        return acre::Result::ok;
    }
    acre::Result enableMicrophone(bool enabled) override {
        microphone_enabled_ = enabled;
        return acre::Result::ok;
    }
    acre::Result microphoneOpen(bool open) override {
        microphone_open_ = open;
        return acre::Result::ok;
    }
    acre::Result localStartSpeaking(acre::Speaking type) override {
        return localStartSpeaking(type, "");
    }
    acre::Result localStartSpeaking(acre::Speaking type, std::string radioId) override {
        speaking_ = type;
        radio_id_ = std::move(radioId);
        return acre::Result::ok;
    }
    acre::Result localStopSpeaking(acre::Speaking) override {
        speaking_ = acre::Speaking::unknown;
        radio_id_.clear();
        return acre::Result::ok;
    }
    std::string getTempFilePath() override { return "."; }
    std::string getConfigFilePath() override { return "."; }
    std::string getUniqueId() override { return identity_; }
    std::string getServerName() override { return room_; }
    std::string getChannelName() override { return room_; }
    std::string getChannelUniqueID() override { return room_; }

    // Sound cues require the Stonks audio sink; don't claim playback succeeded.
    acre::Result playSound(std::string, acre::vec3_fp32_t, float32_t, int32_t) override {
        return acre::Result::notImplemented;
    }
    acre::Result unMuteAll() override {
        muted_.clear();
        return acre::Result::ok;
    }

    // TeamSpeak channel movement does not apply to authenticated LiveKit rooms.
    acre::Result moveToServerTS3Channel() override { return acre::Result::notImplemented; }
    acre::Result moveToPreviousTS3Channel() override { return acre::Result::notImplemented; }
    acre::Result updateTs3ChannelDetails(std::vector<std::string>) override {
        return acre::Result::notImplemented;
    }
    acre::Result updateShouldSwitchTS3Channel(bool state) override {
        switch_channel_ = state;
        return acre::Result::ok;
    }
    bool shouldSwitchTS3Channel() override { return switch_channel_; }
    void setState(acre::State state) override { state_ = state; }
    acre::State getState() const override { return state_; }
    bool radioBackgroundAllowed(std::string *reason = nullptr) override {
        if (reason) *reason = "Stonks Opus background-band compatibility not verified";
        return false;
    }

    void setSession(std::string identity, std::string room) {
        identity_ = std::move(identity);
        room_ = std::move(room);
    }

private:
    acre::State state_ = acre::State::stopped;
    acre::Speaking speaking_ = acre::Speaking::unknown;
    std::unordered_set<acre::id_t> muted_;
    std::string identity_;
    std::string room_;
    std::string radio_id_;
    bool microphone_enabled_ = false;
    bool microphone_open_ = false;
    bool switch_channel_ = false;
};

} // namespace stonks_rr
