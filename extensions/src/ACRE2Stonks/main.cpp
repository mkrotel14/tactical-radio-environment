#include "Engine.h"
#include "StonksClient.h"
#include "StonksCommandServer.h"
#include "LocalPipe.h"
#include "TreAudioProcessor.h"
#include "WindowsAudioPipe.h"

#include <cstdint>
#include <cstdlib>
#include <memory>
#include <iostream>
#include <string>

// A standalone TRE process. The The local pipe is authenticated before TRE starts.
#ifndef ACRE_PIPE_SUFFIX
#define ACRE_PIPE_SUFFIX ""
#endif

int main(int argc, char **argv) {
    if (argc != 4) {
        std::cerr << "Usage: stonks-rr-host <tre-id> <identity> <room>\n";
        return 2;
    }

    std::uint32_t id = 0;
    try {
        const std::string value(argv[1]);
        std::size_t parsed = 0;
        const auto number = std::stoul(value, &parsed);
        if (parsed != value.size() || number == 0 || number > 65535) return 2;
        id = static_cast<std::uint32_t>(number);
    } catch (...) {
        return 2;
    }

    const char *token = std::getenv("STONKS_RR_IPC_TOKEN");
    if (!token || std::string(token).size() < 32) {
        std::cerr << "Missing STONKS_RR_IPC_TOKEN (minimum 32 bytes)\n";
        return 2;
    }
    stonks_rr::LocalPipe pipe;
    const std::string pipeName = R"(\\.\pipe\stonks_rr_control)" ACRE_PIPE_SUFFIX;
    std::cout << "Waiting for authenticated Stonks RR client on " << pipeName << std::endl;
    if (!pipe.listen(pipeName) || !pipe.authenticate(token)) {
        std::cerr << "Stonks RR local IPC authentication failed\n";
        return 1;
    }
    auto *client = new stonks_rr::StonksClient();
    client->setSession(argv[2], argv[3]);
    auto *server = new stonks_rr::StonksCommandServer(
        [&pipe, id](const std::string &command) {
            std::string json = "{\\\"type\\\":\\\"remote_command\\\",\\\"epoch\\\":1,\\\"sender_tre_id\\\":" +
                std::to_string(id) + ",\\\"payload\\\":[";
            for (std::size_t i = 0; i < command.size(); ++i) {
                if (i) json += ",";
                json += std::to_string(static_cast<unsigned char>(command[i]));
            }
            json += "]}";
            return pipe.send(json);
        });

    auto *engine = CEngine::getInstance();
    if (!engine || engine->initialize(client, server,
        "\\\\.\\pipe\\tre_comm_pipe_fromTS" ACRE_PIPE_SUFFIX,
        "\\\\.\\pipe\\tre_comm_pipe_toTS" ACRE_PIPE_SUFFIX) != acre::Result::ok) {
        std::cerr << "Could not initialize TRE\n";
        return 1;
    }
    engine->getSelf()->setId(id);
    if (engine->start(id) != acre::Result::ok) {
        std::cerr << "Could not start TRE\n";
        engine->stop();
        return 1;
    }
    client->start(id);
    // Construct the concrete adapter in the real host build. Audio IPC is
    // intentionally not enabled until the endpoint is authenticated.
    stonks_rr::TreAudioProcessor treAudioProcessor;
    (void)treAudioProcessor;
    std::cout << "TRE host connected to authenticated local IPC." << std::endl;
    // Remote commands remain disabled until LiveKit sender identities are verified.
    std::string message;
    while (pipe.read(message)) {
        if (message == R"({"type":"hello","version":1})") {
            pipe.send(message);
        }
    }
    client->stop();
    engine->stop();
    return 0;
}
