#pragma once
// NetworkServer.h
//
// TCP server side of the FreakDisplay wire protocol (shared/Protocol.h).
// Accepts exactly one client at a time -- the stated use case is one
// notebook as one extended monitor, and supporting N simultaneous clients
// would mean N independent encoder instances (real GPU/CPU cost) for a
// scenario nobody asked for. A second client that connects while one is
// already active receives HelloAck.accepted = 0 and the TCP connection is
// closed; it's free to retry later.
//
// Also owns the UDP discovery responder (see Protocol.h DiscoveryRequest/
// DiscoveryResponse) so the Linux client's "conexão automática" can find
// this Host on the LAN without the user typing an IP.

#include "../../shared/Protocol.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <string>
#include <thread>
#include <atomic>
#include <mutex>
#include <functional>
#include <vector>

#pragma comment(lib, "ws2_32.lib")

namespace FreakDisplay
{
    class NetworkServer
    {
    public:
        struct Callbacks
        {
            std::function<void(const std::string& clientAddr)> onClientConnected;
            std::function<void()> onClientDisconnected;
            std::function<void(uint32_t width, uint32_t height, uint32_t fps)> onSetResolution;
        };

        bool Start(uint16_t port, Callbacks callbacks);
        void Stop();

        bool HasClient() const { return m_clientSocket != INVALID_SOCKET; }

        // Thread-safe; safe to call from the encode/audio-capture threads.
        void SendVideoFrame(uint64_t frameNumber, uint64_t qpcTimestamp, bool keyFrame, const std::vector<uint8_t>& annexB);
        void SendAudioFrame(uint64_t qpcTimestamp, uint32_t sampleRate, uint8_t channels, const int16_t* pcm, size_t sampleCount);

        // Negotiated with the connected client via Hello/HelloAck; the
        // encode pump loop reads this to know the current target.
        struct StreamParams { uint32_t width = 0, height = 0, fps = 60; bool audioEnabled = false; };
        StreamParams GetStreamParams() const { std::lock_guard<std::mutex> lk(m_paramsMutex); return m_params; }
        void SetStreamParams(StreamParams p) { std::lock_guard<std::mutex> lk(m_paramsMutex); m_params = p; }

        ~NetworkServer() { Stop(); }

    private:
        void AcceptLoop();
        void ClientReceiveLoop(SOCKET client);
        bool SendRaw(Protocol::MessageType type, const void* payload, uint32_t payloadLen);
        void DiscoveryResponderLoop();
        void CloseClient();

        SOCKET m_listenSocket = INVALID_SOCKET;
        SOCKET m_clientSocket = INVALID_SOCKET;
        SOCKET m_discoverySocket = INVALID_SOCKET;
        std::thread m_acceptThread;
        std::thread m_receiveThread;
        std::thread m_discoveryThread;
        std::atomic<bool> m_running{ false };
        std::mutex m_sendMutex;
        mutable std::mutex m_paramsMutex;
        StreamParams m_params;
        Callbacks m_callbacks;
        bool m_wsaInitialized = false;
    };
}
