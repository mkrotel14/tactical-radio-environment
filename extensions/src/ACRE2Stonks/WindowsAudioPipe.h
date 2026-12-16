#pragma once

// Windows-only PCM named-pipe server. The endpoint is NOT production-safe
// without a session-bound authentication handshake and restrictive pipe ACL.
// Do not start this listener from the shipping host yet.

#include "AudioPacketProcessor.h"
#include <windows.h>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace stonks_rr {

class WindowsAudioPipe {
public:
    WindowsAudioPipe() = default;
    ~WindowsAudioPipe() { close(); }
    WindowsAudioPipe(const WindowsAudioPipe &) = delete;
    WindowsAudioPipe &operator=(const WindowsAudioPipe &) = delete;

    bool listen(const std::string &name) {
        if (handle_ != INVALID_HANDLE_VALUE) return false;
        handle_ = CreateNamedPipeA(name.c_str(), PIPE_ACCESS_DUPLEX,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
            1, 128 * 1024, 128 * 1024, 0, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE) return false;
        return ConnectNamedPipe(handle_, nullptr) ||
            GetLastError() == ERROR_PIPE_CONNECTED;
    }

    bool processOne(AudioProcessor &processor) {
        std::array<std::uint8_t, 4> header{};
        if (!readAll(header.data(), header.size())) return false;
        const auto length = get32(header.data());
        if (length < 12 || length > maxAudioBody) return false;
        std::vector<std::uint8_t> request(header.begin(), header.end());
        request.resize(4 + length);
        if (!readAll(request.data() + 4, length)) return false;
        std::vector<std::uint8_t> response;
        if (!processAudioPacket(request.data(), request.size(), processor, response))
            return false;
        return writeAll(response.data(), response.size());
    }

    void close() {
        if (handle_ != INVALID_HANDLE_VALUE) {
            DisconnectNamedPipe(handle_);
            CloseHandle(handle_);
            handle_ = INVALID_HANDLE_VALUE;
        }
    }

private:
    bool readAll(void *buffer, std::size_t count) {
        auto *ptr = static_cast<std::uint8_t *>(buffer);
        while (count) {
            DWORD read = 0;
            if (!ReadFile(handle_, ptr, static_cast<DWORD>(count), &read, nullptr) || !read)
                return false;
            ptr += read;
            count -= read;
        }
        return true;
    }
    bool writeAll(const void *buffer, std::size_t count) {
        auto *ptr = static_cast<const std::uint8_t *>(buffer);
        while (count) {
            DWORD written = 0;
            if (!WriteFile(handle_, ptr, static_cast<DWORD>(count), &written, nullptr) || !written)
                return false;
            ptr += written;
            count -= written;
        }
        return true;
    }

    HANDLE handle_ = INVALID_HANDLE_VALUE;
};

} // namespace stonks_rr
