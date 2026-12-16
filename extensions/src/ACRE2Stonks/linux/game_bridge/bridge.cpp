#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <sddl.h>

#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>


#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;
using Deadline = Clock::time_point;
constexpr auto idle = Deadline::max();
constexpr auto timeout = std::chrono::seconds(5);
constexpr int sliceMs = 50;
constexpr DWORD maxMessage = 1024 * 1024;
constexpr DWORD pipeBuffer = 64 * 1024;
constexpr DWORD readChunk = 4096;
constexpr std::size_t headerSize = 4;

std::atomic<bool> stopping{false};
static_assert(decltype(stopping)::is_always_lock_free);
void stop(int) { stopping.store(true, std::memory_order_relaxed); }

struct Fd {
    int value = -1;
    ~Fd() { if (value >= 0) close(value); }
    Fd() = default;
    explicit Fd(int fd) : value(fd) {}
    Fd(const Fd &) = delete;
    Fd &operator=(const Fd &) = delete;
};

struct Handle {
    HANDLE value;
    explicit Handle(HANDLE handle) : value(handle) {}
    ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
    Handle(const Handle &) = delete;
    Handle &operator=(const Handle &) = delete;
};

struct Listener {
    Fd fd;
    std::string dir;
    std::string path;
    bool bound = false;

    ~Listener() {
        if (bound) unlink(path.c_str());
        if (!dir.empty()) rmdir(dir.c_str());
    }

    bool open(const std::string &parent) {
        struct stat info{};
        if (stat(parent.c_str(), &info) < 0) return false;
        if (!S_ISDIR(info.st_mode) || (info.st_uid != geteuid() && info.st_uid != 0) ||
            ((info.st_mode & 0022) && !(info.st_mode & S_ISVTX))) {
            errno = EPERM;
            return false;
        }
        auto tmpl = parent + "/tre-game-bridge.XXXXXX";
        sockaddr_un addr{};
        if (tmpl.size() + sizeof("/bridge.sock") > sizeof(addr.sun_path)) {
            errno = ENAMETOOLONG;
            return false;
        }
        if (!mkdtemp(tmpl.data())) return false; // 0700; never reuse or unlink someone else's endpoint
        dir = tmpl;
        path = dir + "/bridge.sock";
        addr.sun_family = AF_UNIX;
        std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);
        fd.value = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (fd.value < 0 || bind(fd.value, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) < 0) return false;
        bound = true;
        return chmod(path.c_str(), 0600) == 0 && listen(fd.value, 1) == 0;
    }
};

bool sameUser(int fd) {
    ucred cred{};
    socklen_t len = sizeof(cred);
    return getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) == 0 &&
           len == sizeof(cred) && cred.uid == geteuid();
}

// Match the legacy server's restricted DACL; never fall back to a default descriptor.
PSECURITY_DESCRIPTOR pipeSecurity() {
    HANDLE rawToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &rawToken)) return nullptr;
    Handle token(rawToken);
    DWORD size = 0;
    GetTokenInformation(token.value, TokenUser, nullptr, 0, &size);
    std::vector<unsigned char> data(size);
    if (!size || !GetTokenInformation(token.value, TokenUser, data.data(), size, &size)) return nullptr;
    LPSTR sid = nullptr;
    if (!ConvertSidToStringSidA(reinterpret_cast<const TOKEN_USER *>(data.data())->User.Sid, &sid)) return nullptr;
    const std::string sddl = std::string("D:P(A;;GA;;;") + sid + ")(A;;GA;;;SY)(A;;GA;;;BA)";
    LocalFree(sid);
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorA(sddl.c_str(), SDDL_REVISION_1, &sd, nullptr)) return nullptr;
    return sd;
}

HANDLE createPipe(const char *baseName, const char *suffix, SECURITY_ATTRIBUTES &security) {
    const std::string name = std::string(baseName) + suffix;
    // The Arma client opens both handles with GENERIC_READ | GENERIC_WRITE.
    HANDLE pipe = CreateNamedPipeA(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
        1, pipeBuffer, pipeBuffer, 0, &security);
    if (pipe == INVALID_HANDLE_VALUE) std::fprintf(stderr, "CreateNamedPipeA(%s): %u\n", name.c_str(), GetLastError());
    return pipe;
}

struct Io {
    Handle event{CreateEventA(nullptr, TRUE, FALSE, nullptr)};
    OVERLAPPED ov{};
    DWORD connection = ERROR_SUCCESS;

    OVERLAPPED *begin() {
        ResetEvent(event.value);
        ov = {};
        ov.hEvent = event.value;
        return &ov;
    }

    void cancel(HANDLE pipe) {
        // Reap before releasing the overlapped state or its buffer.
        DWORD ignored = 0;
        CancelIoEx(pipe, &ov);
        GetOverlappedResult(pipe, &ov, &ignored, TRUE);
    }

    bool listen(HANDLE pipe) {
        connection = ConnectNamedPipe(pipe, begin()) ? ERROR_SUCCESS : GetLastError();
        if (connection == ERROR_PIPE_CONNECTED) connection = ERROR_SUCCESS;
        if (connection == ERROR_SUCCESS || connection == ERROR_IO_PENDING) return true;
        std::fprintf(stderr, "ConnectNamedPipe: %u\n", connection);
        return false;
    }

    void disconnect(HANDLE pipe) {
        if (connection == ERROR_IO_PENDING) cancel(pipe);
        connection = ERROR_SUCCESS;
        DisconnectNamedPipe(pipe);
    }
};

struct Session {
    HANDLE toGame;   // fromTS
    HANDLE fromGame; // toTS
    int unixPeer = -1;
    Io reader;
    Io writer;
    std::atomic<bool> ended{false};
    std::array<unsigned char, maxMessage + headerSize> toUnix;
    std::array<unsigned char, maxMessage> toPipe;

    Session(HANDLE toGame, HANDLE fromGame) : toGame(toGame), fromGame(fromGame) {}
    ~Session() { disconnect(); }

    bool listen() {
        if (!reader.event.value || !writer.event.value) {
            std::fputs("Cannot create pipe I/O events\n", stderr);
            return false;
        }
        // Arm both instances before accepting a Unix client. Arm toTS first: Arma opens fromTS first.
        return reader.listen(fromGame) && writer.listen(toGame);
    }

    void disconnect() {
        writer.disconnect(toGame);
        reader.disconnect(fromGame);
    }

    bool stopped() const {
        return ended.load(std::memory_order_relaxed) || stopping.load(std::memory_order_relaxed);
    }

    DWORD finish(HANDLE pipe, Io &io, DWORD status, DWORD &count, Deadline until, bool connecting = false) {
        if (status == ERROR_IO_PENDING) {
            DWORD reason = ERROR_OPERATION_ABORTED;
            while (!stopped()) {
                if (Clock::now() >= until) {
                    reason = ERROR_SEM_TIMEOUT;
                    break;
                }
                if (connecting) {
                    pollfd peer{unixPeer, POLLRDHUP, 0};
                    if (poll(&peer, 1, 0) > 0 && peer.revents) break;
                }
                const DWORD wait = WaitForSingleObject(io.event.value, sliceMs);
                if (wait == WAIT_OBJECT_0) return GetOverlappedResult(pipe, &io.ov, &count, FALSE) ? ERROR_SUCCESS : GetLastError();
                if (wait != WAIT_TIMEOUT) {
                    reason = GetLastError();
                    break;
                }
            }
            io.cancel(pipe);
            return reason;
        }
        if (status != ERROR_SUCCESS && status != ERROR_MORE_DATA) return status;
        return GetOverlappedResult(pipe, &io.ov, &count, FALSE) ? ERROR_SUCCESS : GetLastError();
    }

    bool connect(HANDLE pipe, Io &io, Deadline until) {
        if (stopped() || Clock::now() >= until) return false;
        if (io.connection == ERROR_SUCCESS) return true;
        DWORD ignored = 0;
        io.connection = finish(pipe, io, io.connection, ignored, until, true);
        if (io.connection == ERROR_SUCCESS) return true;
        if (!stopped()) std::fprintf(stderr, "Game pipe connection ended: %u\n", io.connection);
        return false;
    }

    enum class Transfer { ok, eof, timeout, stopped, failed };

    Transfer transfer(unsigned char *bytes, std::size_t remaining, bool sending, Deadline &until) {
        while (remaining) {
            if (stopped()) return Transfer::stopped;
            if (Clock::now() >= until) return Transfer::timeout;
            const ssize_t n = sending ? send(unixPeer, bytes, remaining, MSG_NOSIGNAL)
                                      : recv(unixPeer, bytes, remaining, 0);
            if (n > 0) {
                if (until == idle) until = Clock::now() + timeout;
                bytes += n;
                remaining -= static_cast<std::size_t>(n);
                continue;
            }
            if (n == 0) return Transfer::eof;
            if (errno == EINTR) continue;
            if (errno != EAGAIN && errno != EWOULDBLOCK) return Transfer::failed;
            pollfd peer{unixPeer, static_cast<short>(sending ? POLLOUT : POLLIN), 0};
            if (poll(&peer, 1, sliceMs) < 0 && errno != EINTR) return Transfer::failed;
        }
        return Transfer::ok;
    }

    void unixToGame() {
        while (!stopped()) {
            Deadline until = idle;
            unsigned char header[headerSize];
            auto result = transfer(header, sizeof(header), false, until);
            if (result == Transfer::ok) {
                std::uint32_t size = 0;
                for (auto byte : header) size = (size << 8) | byte;
                if (size == 0 || size > maxMessage) {
                    std::fprintf(stderr, "Invalid Unix frame length: %u\n", size);
                    return;
                }
                result = transfer(toPipe.data(), size, false, until);
                if (result == Transfer::ok && !stopped() && Clock::now() < until) {
                    const BOOL ok = WriteFile(toGame, toPipe.data(), size, nullptr, writer.begin());
                    DWORD written = 0;
                    const DWORD error = finish(toGame, writer, ok ? ERROR_SUCCESS : GetLastError(), written, until);
                    if (error == ERROR_SUCCESS && written == size) continue;
                    if (!stopped()) std::fprintf(stderr, "Game pipe write failed: %u (%u bytes)\n", error, written);
                    return;
                }
                if (result == Transfer::ok) result = stopped() ? Transfer::stopped : Transfer::timeout;
            }
            if (result == Transfer::timeout) std::fputs("Unix frame timed out\n", stderr);
            if (result == Transfer::eof && until != idle) std::fputs("Truncated Unix frame\n", stderr);
            if (result == Transfer::failed) std::perror("Unix frame read");
            return;
        }
    }

    void gameToUnix() {
        // Wine validates ReadFile's destination against its own virtual memory views.
        // Read onto this Win32 worker's stack, not directly into a libc heap allocation.
        std::array<unsigned char, readChunk> chunk;
        while (!stopped()) {
            DWORD size = 0;
            Deadline until = idle;
            for (;;) {
                if (stopped()) return;
                if (Clock::now() >= until) {
                    std::fputs("Game pipe frame timed out\n", stderr);
                    return;
                }
                const DWORD capacity = std::min(readChunk, maxMessage - size);
                const BOOL ok = ReadFile(fromGame, chunk.data(), capacity, nullptr, reader.begin());
                DWORD count = 0;
                const DWORD error = finish(fromGame, reader, ok ? ERROR_SUCCESS : GetLastError(), count, until);
                if (stopped()) return;
                if (until == idle) until = Clock::now() + timeout;
                if ((error != ERROR_SUCCESS && error != ERROR_MORE_DATA) || count == 0 || count > capacity) {
                    std::fprintf(stderr, "Game pipe read ended: %u (%u bytes)\n", error, count);
                    return;
                }
                if (error == ERROR_MORE_DATA && size + count == maxMessage) {
                    std::fputs("Oversized game pipe message\n", stderr);
                    return;
                }
                std::memcpy(toUnix.data() + headerSize + size, chunk.data(), count);
                size += count;
                if (error == ERROR_SUCCESS) break;
            }
            for (std::size_t i = 0; i < headerSize; ++i) toUnix[i] = (size >> (8 * (headerSize - 1 - i))) & 0xff;
            const auto result = transfer(toUnix.data(), headerSize + size, true, until);
            if (result == Transfer::ok) continue;
            if (result == Transfer::timeout) std::fputs("Unix frame write timed out\n", stderr);
            if (result == Transfer::failed) std::perror("Unix frame write");
            return;
        }
    }

    static DWORD WINAPI readGame(void *context) {
        auto &session = *static_cast<Session *>(context);
        session.gameToUnix();
        session.ended.store(true, std::memory_order_relaxed);
        return 0;
    }

    bool run(int peer) {
        unixPeer = peer;
        ended.store(false, std::memory_order_relaxed);
        const auto until = Clock::now() + timeout;
        if (!connect(toGame, writer, until) || !connect(fromGame, reader, until)) return true;
        // Use a Win32-created worker so its Win32 calls run on a Wine-initialized thread.
        Handle thread(CreateThread(nullptr, 0, readGame, this, 0, nullptr));
        if (!thread.value) {
            std::fprintf(stderr, "CreateThread: %u\n", GetLastError());
            return false;
        }
        unixToGame();
        ended.store(true, std::memory_order_relaxed);
        WaitForSingleObject(thread.value, INFINITE);
        return true;
    }
};
} // namespace

int main(int argc, char **argv) {
    const char *suffix = "_tretest";
    std::string parent = "/tmp";
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--legacy-names") == 0) suffix = "";
        else if (std::strcmp(argv[i], "--socket-parent") == 0 && i + 1 < argc && argv[i + 1][0] == '/') parent = argv[++i];
        else {
            std::fputs("Usage: tre-game-bridge.exe [--legacy-names] [--socket-parent ABSOLUTE_TRUSTED_DIR]\n", stderr);
            return 2;
        }
    }

    umask(0077);
    struct sigaction action{};
    action.sa_handler = stop;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGINT, &action, nullptr) < 0 || sigaction(SIGTERM, &action, nullptr) < 0) {
        std::perror("Installing shutdown handlers");
        return 1;
    }
    auto *sd = pipeSecurity();
    if (!sd) {
        std::fprintf(stderr, "Pipe security setup failed: %u\n", GetLastError());
        return 1;
    }
    SECURITY_ATTRIBUTES security{sizeof(security), sd, FALSE};
    const Handle toGame(createPipe(R"(\\.\pipe\tre_comm_pipe_fromTS)", suffix, security));
    const Handle fromGame(toGame.value == INVALID_HANDLE_VALUE ? INVALID_HANDLE_VALUE :
        createPipe(R"(\\.\pipe\tre_comm_pipe_toTS)", suffix, security));
    LocalFree(sd);
    if (fromGame.value == INVALID_HANDLE_VALUE) return 1;

    Listener listener;
    if (!listener.open(parent)) {
        std::perror("Creating private Unix listener");
        return 1;
    }
    auto session = std::make_unique<Session>(toGame.value, fromGame.value);
    if (!session->listen()) return 1;
    std::printf("socket=%s\n", listener.path.c_str());
    std::fflush(stdout);
    while (!stopping.load(std::memory_order_relaxed)) {
        pollfd incoming{listener.fd.value, POLLIN, 0};
        const int ready = poll(&incoming, 1, sliceMs);
        if (ready == 0 || (ready < 0 && errno == EINTR)) continue;
        if (ready < 0) {
            std::perror("Unix listener poll");
            return 1;
        }
        const Fd peer(accept4(listener.fd.value, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC));
        if (peer.value < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR || errno == ECONNABORTED) continue;
            std::perror("Unix accept");
            return 1;
        }
        if (!sameUser(peer.value)) {
            std::fputs("Rejected Unix peer: same UID required\n", stderr);
            continue;
        }
        if (!session->run(peer.value)) return 1;
        if (stopping.load(std::memory_order_relaxed)) break;
        session->disconnect();
        if (!session->listen()) return 1;
    }
}
