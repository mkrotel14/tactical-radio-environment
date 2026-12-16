#pragma once

#include "IServer.h"
#include "IMessage.h"
#include "Engine.h"
#include "TextMessage.h"
#include "RemoteCommand.h"

#include <cstdint>
#include <functional>
#include <mutex>
#include <string>

namespace stonks_rr {

// Transport-neutral IServer: the authenticated IPC layer owns delivery.
class StonksCommandServer final : public IServer {
public:
    using SendCallback = std::function<bool(const std::string &)>;

    explicit StonksCommandServer(SendCallback send) : send_(std::move(send)) {}

    acre::Result initialize() override {
        std::lock_guard<std::mutex> lock(mutex_);
        connected_ = true;
        return acre::Result::ok;
    }
    acre::Result shutdown() override {
        std::lock_guard<std::mutex> lock(mutex_);
        connected_ = false;
        return acre::Result::ok;
    }

    acre::Result sendMessage(IMessage *const message) override {
        if (!message) return acre::Result::invalidPacket;
        std::string data(reinterpret_cast<const char *>(message->getData()), message->getLength());
        delete message;
        SendCallback callback;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!connected_) return acre::Result::error;
            callback = send_;
        }
        return callback && callback(data) ? acre::Result::ok : acre::Result::error;
    }

    // Unauthenticated remote commands are forbidden; use handleAuthenticatedMessage.
    acre::Result handleMessage(unsigned char *const) override {
        return acre::Result::invalidPacket;
    }

    acre::Result handleAuthenticatedMessage(const std::string &command, acre::id_t senderId) {
        if (senderId == 0 || senderId > 65535 ||
            !tre::remote::accept(command.c_str(), true, senderId)) {
            return acre::Result::invalidPacket;
        }
        auto *engine = CEngine::getInstance();
        if (!engine || !engine->getRpcEngine()) return acre::Result::error;
        std::string mutableCommand(command);
        return engine->getRpcEngine()->runProcedure(
            this, new CTextMessage(&mutableCommand[0], mutableCommand.size()));
    }

    acre::Result release() override { return shutdown(); }
    void setConnected(const bool value) override {
        std::lock_guard<std::mutex> lock(mutex_);
        connected_ = value;
    }
    bool getConnected() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return connected_;
    }
    void setId(const acre::id_t value) override {
        std::lock_guard<std::mutex> lock(mutex_);
        id_ = value;
    }
    acre::id_t getId() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return id_;
    }

private:
    mutable std::mutex mutex_;
    SendCallback send_;
    acre::id_t id_ = 0;
    bool connected_ = false;
};

} // namespace stonks_rr
