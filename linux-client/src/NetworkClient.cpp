#include "NetworkClient.h"
#include "Discovery.h"
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <cstring>
#include <chrono>
#include <thread>

using namespace FreakDisplay;
using namespace FreakDisplay::Protocol;

void NetworkClient::Start(std::string host, uint16_t port, Callbacks callbacks)
{
    if (m_running) return;
    m_configuredHost = std::move(host);
    m_port = port;
    m_callbacks = std::move(callbacks);
    m_running = true;
    m_worker = std::thread(&NetworkClient::WorkerLoop, this);
}

void NetworkClient::Stop()
{
    m_running = false;
    if (m_socket >= 0) { shutdown(m_socket, SHUT_RDWR); close(m_socket); m_socket = -1; }
    if (m_worker.joinable()) m_worker.join();
}

void NetworkClient::WorkerLoop()
{
    int backoffMs = 1000;
    const int maxBackoffMs = 8000;

    while (m_running)
    {
        std::string ip = m_configuredHost;
        uint16_t port = m_port;

        if (ip.empty())
        {
            auto hosts = DiscoverHosts(1500);
            if (!hosts.empty())
            {
                ip = hosts.front().ip;
                port = hosts.front().port;
            }
        }

        bool ok = !ip.empty() && ConnectOnce(ip, port);
        if (ok)
        {
            {
                std::lock_guard<std::mutex> lk(m_mutex);
                m_currentIp = ip;
            }
            m_connected = true;
            backoffMs = 1000; // reset backoff after a successful session
            if (m_callbacks.onConnected) m_callbacks.onConnected();

            ReceiveUntilDisconnect();

            m_connected = false;
            if (m_socket >= 0) { close(m_socket); m_socket = -1; }
            if (m_callbacks.onDisconnected) m_callbacks.onDisconnected();
        }
        else
        {
            if (m_callbacks.onDisconnected) m_callbacks.onDisconnected();
        }

        if (!m_running) break;

        // Exponential backoff, capped, so a Host that's simply off for the
        // evening doesn't make the client hammer the network every second.
        for (int waited = 0; waited < backoffMs && m_running; waited += 100)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        backoffMs = std::min(backoffMs * 2, maxBackoffMs);
    }
}

bool NetworkClient::ConnectOnce(const std::string& ip, uint16_t port)
{
    m_socket = socket(AF_INET, SOCK_STREAM, 0);
    if (m_socket < 0) return false;

    timeval tv{ 3, 0 };
    setsockopt(m_socket, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(m_socket, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) != 1) { close(m_socket); m_socket = -1; return false; }

    if (connect(m_socket, (sockaddr*)&addr, sizeof(addr)) != 0) { close(m_socket); m_socket = -1; return false; }

    int nodelay = 1;
    setsockopt(m_socket, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));

    HelloPayload hello{};
    hello.protocolVersion = kProtocolVersion;
    gethostname(hello.clientName, sizeof(hello.clientName) - 1);
    if (!SendRaw(MessageType::Hello, &hello, sizeof(hello))) { close(m_socket); m_socket = -1; return false; }

    FrameHeader header;
    if (recv(m_socket, &header, sizeof(header), MSG_WAITALL) != (ssize_t)sizeof(header) ||
        header.magic != kMagic || static_cast<MessageType>(header.type) != MessageType::HelloAck)
    {
        close(m_socket); m_socket = -1; return false;
    }

    std::vector<uint8_t> payload(header.length);
    if (header.length > 0 && recv(m_socket, payload.data(), header.length, MSG_WAITALL) != (ssize_t)header.length)
    {
        close(m_socket); m_socket = -1; return false;
    }

    if (payload.size() < sizeof(HelloAckPayload)) { close(m_socket); m_socket = -1; return false; }
    auto* ack = reinterpret_cast<HelloAckPayload*>(payload.data());
    if (!ack->accepted) { close(m_socket); m_socket = -1; return false; }

    // Disable the connect-phase timeouts for the long-lived receive loop --
    // we want recv() to block indefinitely for video frames, and rely on
    // Heartbeat messages / TCP keepalive to detect a dead peer instead.
    timeval noTimeout{ 0, 0 };
    setsockopt(m_socket, SOL_SOCKET, SO_RCVTIMEO, &noTimeout, sizeof(noTimeout));

    if (m_callbacks.onHelloAck)
        m_callbacks.onHelloAck(ack->width, ack->height, ack->fps, ack->audioEnabled != 0, ack->audioSampleRate, ack->audioChannels);

    return true;
}

void NetworkClient::ReceiveUntilDisconnect()
{
    std::vector<uint8_t> buf(1 << 20); // 1 MiB scratch, grows if a frame is bigger

    while (m_running)
    {
        if (m_hasPendingRes.exchange(false))
        {
            SetResolutionPayload req{ m_pendingResW, m_pendingResH, m_pendingResFps };
            SendRaw(MessageType::SetResolution, &req, sizeof(req));
        }

        FrameHeader header;
        ssize_t got = recv(m_socket, &header, sizeof(header), MSG_WAITALL);
        if (got != (ssize_t)sizeof(header) || header.magic != kMagic) break;

        if (header.length > buf.size()) buf.resize(header.length);
        if (header.length > 0)
        {
            ssize_t payloadGot = recv(m_socket, buf.data(), header.length, MSG_WAITALL);
            if (payloadGot != (ssize_t)header.length) break;
        }

        switch (static_cast<MessageType>(header.type))
        {
        case MessageType::VideoFrame:
            if (header.length >= sizeof(VideoFramePayload) && m_callbacks.onVideoFrame)
            {
                auto* f = reinterpret_cast<VideoFramePayload*>(buf.data());
                const uint8_t* bitstream = buf.data() + sizeof(VideoFramePayload);
                size_t bitstreamLen = header.length - sizeof(VideoFramePayload);
                m_callbacks.onVideoFrame(bitstream, bitstreamLen, f->frameNumber, f->captureQpcTimestamp, f->keyFrame != 0);
            }
            break;
        case MessageType::AudioFrame:
            if (header.length >= sizeof(AudioFramePayload) && m_callbacks.onAudioFrame)
            {
                auto* a = reinterpret_cast<AudioFramePayload*>(buf.data());
                const uint8_t* pcmBytes = buf.data() + sizeof(AudioFramePayload);
                size_t pcmLen = header.length - sizeof(AudioFramePayload);
                m_callbacks.onAudioFrame(pcmBytes, pcmLen / sizeof(int16_t), a->sampleRate, a->channels);
            }
            break;
        case MessageType::Heartbeat:
            if (header.length >= sizeof(HeartbeatPayload))
            {
                auto* hb = reinterpret_cast<HeartbeatPayload*>(buf.data());
                if (!hb->isReply)
                {
                    HeartbeatPayload pong = *hb;
                    pong.isReply = 1;
                    SendRaw(MessageType::Heartbeat, &pong, sizeof(pong));
                }
            }
            break;
        case MessageType::Goodbye:
            return;
        default:
            break;
        }
    }
}

bool NetworkClient::SendRaw(MessageType type, const void* payload, uint32_t len)
{
    if (m_socket < 0) return false;
    FrameHeader header{ kMagic, static_cast<uint8_t>(type), len };
    if (send(m_socket, &header, sizeof(header), MSG_NOSIGNAL) != (ssize_t)sizeof(header)) return false;
    if (len > 0 && send(m_socket, payload, len, MSG_NOSIGNAL) != (ssize_t)len) return false;
    return true;
}

void NetworkClient::RequestResolution(uint32_t width, uint32_t height, uint32_t fps)
{
    m_pendingResW = width; m_pendingResH = height; m_pendingResFps = fps;
    m_hasPendingRes = true;
}
