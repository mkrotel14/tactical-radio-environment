#include "Engine.h"
#include "StonksClient.h"
#include "StonksCommandServer.h"

#include <cstdint>
#include <iostream>
#include <string>

// A standalone TRE process. The IPC callback is deliberately fail-closed until
// a locally authenticated Stonks transport is connected.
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

    auto *client = new stonks_rr::StonksClient();
    client->setSession(argv[2], argv[3]);
    auto *server = new stonks_rr::StonksCommandServer(
        [](const std::string &) { return false; });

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
    std::cout << "TRE host started; authenticated IPC transport not connected. Press Enter to stop.\n";
    std::string line;
    std::getline(std::cin, line);
    client->stop();
    engine->stop();
    return 0;
}
