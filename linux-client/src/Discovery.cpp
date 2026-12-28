#include "Discovery.h"
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <cstring>
#include <chrono>

using namespace FreakDisplay;
using namespace FreakDisplay::Protocol;

std::vector<DiscoveredHost> FreakDisplay::DiscoverHosts(int timeoutMs)
{
    std::vector<DiscoveredHost> results;

    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) return results;

    int broadcastEnable = 1;
    setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &broadcastEnable, sizeof(broadcastEnable));

    timeval tv{ 0, 200 * 1000 };
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    sockaddr_in bindAddr{};
    bindAddr.sin_family = AF_INET;
    bindAddr.sin_addr.s_addr = INADDR_ANY;
    bindAddr.sin_port = 0; // ephemeral source port for the reply to target
    bind(sock, (sockaddr*)&bindAddr, sizeof(bindAddr));

    DiscoveryRequest req{ kDiscoveryMagic };
    sockaddr_in broadcastAddr{};
    broadcastAddr.sin_family = AF_INET;
    broadcastAddr.sin_port = htons(kDiscoveryPort);
    broadcastAddr.sin_addr.s_addr = htonl(INADDR_BROADCAST);

    sendto(sock, &req, sizeof(req), 0, (sockaddr*)&broadcastAddr, sizeof(broadcastAddr));

    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline)
    {
        char buf[128];
        sockaddr_in from{};
        socklen_t fromLen = sizeof(from);
        ssize_t got = recvfrom(sock, buf, sizeof(buf), 0, (sockaddr*)&from, &fromLen);
        if (got == (ssize_t)sizeof(DiscoveryResponse))
        {
            auto* resp = reinterpret_cast<DiscoveryResponse*>(buf);
            if (resp->magic == kDiscoveryMagic)
            {
                DiscoveredHost h;
                h.ip = inet_ntoa(from.sin_addr);
                h.port = resp->tcpPort;
                h.name = std::string(resp->hostName, strnlen(resp->hostName, sizeof(resp->hostName)));

                bool dup = false;
                for (auto& existing : results) if (existing.ip == h.ip) { dup = true; break; }
                if (!dup) results.push_back(h);
            }
        }
    }

    close(sock);
    return results;
}
