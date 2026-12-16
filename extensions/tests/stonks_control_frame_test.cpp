#include "../src/ACRE2Stonks/ControlFrame.h"
#include <cassert>
#include <string>
#include <vector>

int main() {
    const std::string json = R"({"type":"hello","version":1})";
    std::vector<std::uint8_t> encoded;
    assert(stonks_rr::encodeControlFrame(json, encoded));
    assert(encoded.size() == json.size() + 4);
    assert(encoded[0] == json.size());
    std::string decoded;
    assert(stonks_rr::decodeControlFrame(encoded, decoded));
    assert(decoded == json);
    encoded.pop_back();
    assert(!stonks_rr::decodeControlFrame(encoded, decoded));
    assert(!stonks_rr::encodeControlFrame("", encoded));
    assert(!stonks_rr::encodeControlFrame(std::string(stonks_rr::kMaxControlBytes + 1, 'x'), encoded));
    return 0;
}
