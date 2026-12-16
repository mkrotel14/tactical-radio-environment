#pragma once

#include "ControlFrame.h"
#include <windows.h>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <string>
#include <vector>

namespace stonks_rr {

class LocalPipe {
public:
    ~LocalPipe() { close(); }
    LocalPipe(const LocalPipe &) = delete;
    LocalPipe &operator=(const LocalPipe &) = delete;
    LocalPipe() = default;

    bool listen(const std::string &name) {
        // Restrict to the current logon session and reject remote pipe clients.
        handle_ = CreateNamedPipeA(name.c_str(), PIPE_ACCESS_DUPLEX,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
            1, 128 * 1024, 128 * 1024, 0, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE) return false;
        return ConnectNamedPipe(handle_, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED;
    }

    bool authenticate(const std::string &secret) {
        if (secret.size() < 32 || secret.size() > 256) return false;
        std::string payload;
        if (!read(payload)) return false;
        const std::string expected = std::string("{\"type\":\"auth\",\"token\":\"") + secret + "\"}";
        if (payload.size() != expected.size()) return false;
        unsigned char diff = 0;
        for (std::size_t i = 0; i < payload.size(); ++i)
            diff |= static_cast<unsigned char>(payload[i] ^ expected[i]);
        return diff == 0;
    }

    bool send(const std::string &json) {
        std::vector<std::uint8_t> bytes;
        if (!encodeControlFrame(json, bytes)) return false;
        std::lock_guard<std::mutex> lock(write_mutex_);
        return writeAll(bytes.data(), bytes.size());
    }

    bool read(std::string &json) {
        std::array<std::uint8_t, 4> header{};
        if (!readAll(header.data(), header.size())) return false;
        std::uint32_t length = 0;
        for (unsigned i = 0; i < 4; ++i)
            length |= static_cast<std::uint32_t>(header[i]) << (8 * i);
        if (length == 0 || length > kMaxControlBytes) return false;
        std::vector<std::uint8_t> frame(header.begin(), header.end());
        frame.resize(4 + length);
        if (!readAll(frame.data() + 4, length)) return false;
        return decodeControlFrame(frame, json);
    }

    void close() {
        if (handle_ != INVALID_HANDLE_VALUE) {
            FlushFileBuffers(handle_);
            DisconnectNamedPipe(handle_);
            CloseHandle(handle_);
            handle_ = INVALID_HANDLE_VALUE;
        }
    }

private:
    bool readAll(void *buffer, std::size_t size) {
        auto *data = static_cast<std::uint8_t *>(buffer);
        while (size) {
            DWORD count = 0;
            if (!ReadFile(handle_, data, static_cast<DWORD>(size), &count, nullptr) || !count)
                return false;
            data += count;
            size -= count;
        }
        return true;
    }

    bool writeAll(const void *buffer, std::size_t size) {
        auto *data = static_cast<const std::uint8_t *>(buffer);
        while (size) {
            DWORD count = 0;
            if (!WriteFile(handle_, data, static_cast<DWORD>(size), &count, nullptr) || !count)
                return false;
            data += count;
            size -= count;
        }
        return true;
    }

    HANDLE handle_ = INVALID_HANDLE_VALUE;
    std::mutex write_mutex_;
};

} // namespace stonks_rr
