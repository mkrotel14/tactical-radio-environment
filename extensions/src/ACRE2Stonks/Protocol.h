#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace stonks_rr {

// This ID is room-scoped. LiveKit identities are never used as TRE wire IDs.
using ParticipantId = std::uint16_t;
constexpr ParticipantId kInvalidParticipantId = 0;
constexpr std::uint32_t kProtocolVersion = 1;

// The Stonks session coordinator distributes the same mapping to every peer.
// Callers must authenticate the LiveKit sender before resolving its TRE ID.
class ParticipantRegistry {
public:
    bool join(std::string identity, ParticipantId id) {
        if (identity.empty() || id == kInvalidParticipantId ||
            by_identity_.count(identity) != 0 || by_id_.count(id) != 0) {
            return false;
        }
        by_id_.emplace(id, identity);
        by_identity_.emplace(std::move(identity), id);
        return true;
    }

    std::optional<ParticipantId> idFor(std::string_view identity) const {
        auto it = by_identity_.find(std::string(identity));
        if (it == by_identity_.end()) return std::nullopt;
        return it->second;
    }

    std::optional<std::string> identityFor(ParticipantId id) const {
        auto it = by_id_.find(id);
        if (it == by_id_.end()) return std::nullopt;
        return it->second;
    }

    bool leave(std::string_view identity) {
        auto it = by_identity_.find(std::string(identity));
        if (it == by_identity_.end()) return false;
        by_id_.erase(it->second);
        by_identity_.erase(it);
        return true;
    }

    void reset() {
        by_id_.clear();
        by_identity_.clear();
    }

private:
    std::unordered_map<std::string, ParticipantId> by_identity_;
    std::unordered_map<ParticipantId, std::string> by_id_;
};

} // namespace stonks_rr
