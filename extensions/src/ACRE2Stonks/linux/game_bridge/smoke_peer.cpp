// Independent game-side fixture, not linked to the relay or its Unix framing code.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstdio>
#include <cstring>
#include <vector>

namespace {
constexpr DWORD mib = 1024 * 1024;

HANDLE openPipe(const char *name) {
    const HANDLE pipe = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                  SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
    DWORD mode = PIPE_READMODE_MESSAGE;
    if (pipe != INVALID_HANDLE_VALUE && SetNamedPipeHandleState(pipe, &mode, nullptr, nullptr)) return pipe;
    std::fprintf(stderr, "Smoke peer open/state: %u\n", GetLastError());
    if (pipe != INVALID_HANDLE_VALUE) CloseHandle(pipe);
    return INVALID_HANDLE_VALUE;
}

bool put(HANDLE pipe, const void *bytes, DWORD size) {
    DWORD written = 0;
    if (WriteFile(pipe, bytes, size, &written, nullptr) && written == size) return true;
    std::fprintf(stderr, "Smoke peer write: %u (%u bytes)\n", GetLastError(), written);
    return false;
}

bool expect(HANDLE pipe, const void *bytes, DWORD size) {
    DWORD offset = 0;
    for (;;) {
        char chunk[4096];
        DWORD count = 0;
        const BOOL done = ReadFile(pipe, chunk, sizeof(chunk), &count, nullptr);
        const DWORD error = done ? ERROR_SUCCESS : GetLastError();
        if ((error != ERROR_SUCCESS && error != ERROR_MORE_DATA) || !count || count > size - offset ||
            std::memcmp(chunk, static_cast<const char *>(bytes) + offset, count) != 0) {
            std::fprintf(stderr, "Smoke peer wrong message at offset %u (error %u, %u bytes)\n", offset, error, count);
            return false;
        }
        offset += count;
        if (done) return offset == size;
    }
}

bool fixtures(HANDLE fromTs, HANDLE toTs) {
    constexpr char game1[] = "probe_game,17,radio";
    constexpr char game2[] = "probe_game,18,\0"; // includes two trailing NULs
    constexpr char host1[] = "probe_host,1,\0middle"; // interior and trailing NUL
    constexpr char host2[] = "probe_host,2,";
    std::vector<unsigned char> big(mib);
    for (DWORD i = 0; i < mib; ++i) big[i] = i % 251;
    if (!put(toTs, game1, sizeof(game1) - 1) || !put(toTs, game2, sizeof(game2)) || !put(toTs, big.data(), mib)) return false;
    for (DWORD i = 0; i < mib; ++i) big[i] = 250 - (i % 251);
    return expect(fromTs, host1, sizeof(host1)) && expect(fromTs, host2, sizeof(host2) - 1) && expect(fromTs, big.data(), mib);
}

bool probeRpc(HANDLE fromTs, HANDLE toTs) {
    const auto exchange = [&](const auto &request, const auto &reply) {
        return put(toTs, request, sizeof(request) - 1) && expect(fromTs, reply, sizeof(reply));
    };
    return exchange("ping:", "pong:0.000000,") &&
        exchange("getClientID:2:17,76561198000000000,", "handleGetClientID:27,2:17,") &&
        exchange("getClientID:3:29,,", "handleGetClientID:27,3:29,") &&
        exchange("getPluginVersion:,", "handleGetPluginVersion:1.1.0.1");
}
} // namespace

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    const HANDLE fromTs = openPipe(R"(\\.\pipe\tre_comm_pipe_fromTS_tretest)");
    if (fromTs == INVALID_HANDLE_VALUE) return 1;
    const HANDLE toTs = openPipe(R"(\\.\pipe\tre_comm_pipe_toTS_tretest)");
    if (toTs == INVALID_HANDLE_VALUE) {
        CloseHandle(fromTs);
        return 1;
    }
    std::puts("ready");
    std::fflush(stdout);
    bool ok = true;
    if (std::strcmp(argv[1], "roundtrip") == 0) {
        ok = fixtures(fromTs, toTs);
        if (ok) {
            std::puts("verified");
            std::fflush(stdout);
            std::getchar();
        }
    } else if (std::strcmp(argv[1], "rpc") == 0) {
        ok = probeRpc(fromTs, toTs);
    } else if (std::strcmp(argv[1], "oversize") == 0) {
        std::vector<char> oversized(mib + 1, 'x');
        // The write may complete or the relay may disconnect after reading its bounded prefix.
        DWORD written = 0;
        if (!WriteFile(toTs, oversized.data(), static_cast<DWORD>(oversized.size()), &written, nullptr)) {
            const auto error = GetLastError();
            ok = error == ERROR_BROKEN_PIPE || error == ERROR_NO_DATA || error == ERROR_PIPE_NOT_CONNECTED;
            if (!ok) std::fprintf(stderr, "Smoke peer oversized write: %u\n", error);
        }
        std::getchar();
    } else if (std::strcmp(argv[1], "reject") == 0) {
        char byte;
        DWORD count = 0;
        const BOOL received = ReadFile(fromTs, &byte, 1, &count, nullptr);
        const DWORD error = received ? ERROR_SUCCESS : GetLastError();
        ok = count == 0 && (error == ERROR_BROKEN_PIPE || error == ERROR_NO_DATA || error == ERROR_PIPE_NOT_CONNECTED);
        if (!ok) std::fprintf(stderr, "Malformed Unix frame reached the game: %u (%u bytes)\n", error, count);
    } else if (std::strcmp(argv[1], "idle") == 0) {
        std::getchar();
    } else {
        ok = false;
    }
    CloseHandle(toTs);
    CloseHandle(fromTs);
    return ok ? 0 : 1;
}
