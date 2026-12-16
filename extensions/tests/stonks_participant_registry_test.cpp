#include "../src/ACRE2Stonks/Protocol.h"

#include <cassert>

int main() {
    stonks_rr::ParticipantRegistry registry;
    assert(!registry.join("", 1));
    assert(!registry.join("alice", 0));
    assert(registry.join("alice", 1));
    assert(registry.join("bob", 65535));
    assert(!registry.join("alice", 2));
    assert(!registry.join("eve", 1));
    assert(registry.idFor("alice") == 1);
    assert(registry.identityFor(65535) == "bob");
    assert(!registry.idFor("unknown"));
    assert(registry.leave("alice"));
    assert(!registry.leave("alice"));
    assert(registry.join("carol", 1));
    registry.reset();
    assert(!registry.idFor("carol"));
    assert(!registry.identityFor(65535));
}
