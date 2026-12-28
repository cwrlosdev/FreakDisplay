#pragma once
// Discovery.h
//
// Implements the client side of "conexão automática": broadcasts a
// DiscoveryRequest on the LAN and collects DiscoveryResponses from any
// FreakDisplay Host currently accepting connections. See
// shared/Protocol.h for the on-wire format and the rationale (manual IP
// entry remains available as a fallback for networks that block broadcast).

#include "../../shared/Protocol.h"
#include <string>
#include <vector>
#include <cstdint>

namespace FreakDisplay
{
    struct DiscoveredHost
    {
        std::string ip;
        uint16_t port;
        std::string name;
    };

    // Blocks for up to timeoutMs collecting responses, then returns whatever
    // arrived (possibly empty if no Host answered).
    std::vector<DiscoveredHost> DiscoverHosts(int timeoutMs = 1500);
}
