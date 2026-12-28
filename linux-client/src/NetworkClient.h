#pragma once
// NetworkClient.h
//
// Client side of the FreakDisplay wire protocol. Owns a background thread
// that implements the full connect -> handshake -> receive -> (on failure)
// backoff -> retry cycle, which is what satisfies "reconexão automática em
// caso de queda" -- the rest of the app just calls Start() once and reacts
// to the callbacks; it never has to know whether this is the first
// connection attempt or the fortieth retry after someone walked past and
// unplugged the Ethernet cable.

#include "../../shared/Protocol.h"
#include <string>
#include <thread>
#include <atomic>
#include <mutex>
#include <functional>
#include <vector>
#include <cstdint>

namespace FreakDisplay
{
    class NetworkClient
    {
    public:
        struct Callbacks
        {
            std::function<void()> onConnected;
            std::function<void()> onDisconnected; // also fired between retries, for UI feedback
            std::function<void(uint32_t width, uint32_t height, uint32_t fps, bool audioEnabled, uint32_t audioRate, uint8_t audioChannels)> onHelloAck;
            std::function<void(const uint8_t* annexB, size_t len, uint64_t frameNumber, uint64_t qpcTimestamp, bool keyFrame)> onVideoFrame;
            std::function<void(const uint8_t* pcm, size_t sampleCount, uint32_t sampleRate, uint8_t channels)> onAudioFrame;
        };

        // host empty => rely entirely on auto-discovery each retry (see
        // Discovery.h); non-empty => connect there directly, falling back
        // to discovery only if that specific address stops responding for
        // a while (handles the Host's IP changing after a DHCP renewal).
        void Start(std::string host, uint16_t port, Callbacks callbacks);
        void Stop();
        void RequestResolution(uint32_t width, uint32_t height, uint32_t fps);
        bool IsConnected() const { return m_connected; }
        std::string CurrentHostIp() const { std::lock_guard<std::mutex> lk(m_mutex); return m_currentIp; }

        ~NetworkClient() { Stop(); }

    private:
        void WorkerLoop();
        bool ConnectOnce(const std::string& ip, uint16_t port);
        void ReceiveUntilDisconnect();
        bool SendRaw(Protocol::MessageType type, const void* payload, uint32_t len);

        std::string m_configuredHost;
        uint16_t m_port = Protocol::kDefaultPort;
        Callbacks m_callbacks;
        std::thread m_worker;
        std::atomic<bool> m_running{ false };
        std::atomic<bool> m_connected{ false };
        int m_socket = -1;
        mutable std::mutex m_mutex;
        std::string m_currentIp;

        std::atomic<uint32_t> m_pendingResW{ 0 };
        std::atomic<uint32_t> m_pendingResH{ 0 };
        std::atomic<uint32_t> m_pendingResFps{ 0 };
        std::atomic<bool> m_hasPendingRes{ false };
    };
}
