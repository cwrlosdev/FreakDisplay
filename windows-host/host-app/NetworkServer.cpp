#include "NetworkServer.h"
#include <cstring>

using namespace FreakDisplay;
using namespace FreakDisplay::Protocol;

bool NetworkServer::Start(uint16_t port, Callbacks callbacks)
{
    m_callbacks = std::move(callbacks);

    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) return false;
    m_wsaInitialized = true;

    m_listenSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (m_listenSocket == INVALID_SOCKET) return false;

    BOOL yes = TRUE;
    setsockopt(m_listenSocket, SOL_SOCKET, SO_REUSEADDR, (const char*)&yes, sizeof(yes));

    sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(port);

    if (bind(m_listenSocket, (sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR) return false;
    if (listen(m_listenSocket, 1) == SOCKET_ERROR) return false;

    m_discoverySocket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (m_discoverySocket != INVALID_SOCKET)
    {
        setsockopt(m_discoverySocket, SOL_SOCKET, SO_REUSEADDR, (const char*)&yes, sizeof(yes));
        sockaddr_in discAddr = {};
        discAddr.sin_family = AF_INET;
        discAddr.sin_addr.s_addr = INADDR_ANY;
        discAddr.sin_port = htons(kDiscoveryPort);
        bind(m_discoverySocket, (sockaddr*)&discAddr, sizeof(discAddr));
    }

    m_running = true;
    m_acceptThread = std::thread(&NetworkServer::AcceptLoop, this);
    if (m_discoverySocket != INVALID_SOCKET)
        m_discoveryThread = std::thread(&NetworkServer::DiscoveryResponderLoop, this);

    return true;
}

void NetworkServer::AcceptLoop()
{
    while (m_running)
    {
        sockaddr_in clientAddr = {};
        int addrLen = sizeof(clientAddr);
        SOCKET client = accept(m_listenSocket, (sockaddr*)&clientAddr, &addrLen);
        if (client == INVALID_SOCKET)
        {
            if (!m_running) break;
            continue;
        }

        if (m_clientSocket != INVALID_SOCKET)
        {
            // Already have a client: politely refuse the new one (see
            // NetworkServer.h for why only one client is supported).
            closesocket(client);
            continue;
        }

        BOOL nodelay = TRUE;
        setsockopt(client, IPPROTO_TCP, TCP_NODELAY, (const char*)&nodelay, sizeof(nodelay));

        m_clientSocket = client;

        char ipStr[INET_ADDRSTRLEN] = {};
        inet_ntop(AF_INET, &clientAddr.sin_addr, ipStr, sizeof(ipStr));
        if (m_callbacks.onClientConnected) m_callbacks.onClientConnected(ipStr);

        if (m_receiveThread.joinable()) m_receiveThread.join();
        m_receiveThread = std::thread(&NetworkServer::ClientReceiveLoop, this, client);
    }
}

void NetworkServer::ClientReceiveLoop(SOCKET client)
{
    std::vector<uint8_t> recvBuf(65536);

    for (;;)
    {
        FrameHeader header;
        int got = recv(client, (char*)&header, sizeof(header), MSG_WAITALL);
        if (got != sizeof(header) || header.magic != kMagic) break;

        if (header.length > recvBuf.size()) recvBuf.resize(header.length);
        if (header.length > 0)
        {
            int payloadGot = recv(client, (char*)recvBuf.data(), header.length, MSG_WAITALL);
            if (payloadGot != (int)header.length) break;
        }

        switch (static_cast<MessageType>(header.type))
        {
        case MessageType::Hello:
        {
            HelloAckPayload ack = {};
            StreamParams p = GetStreamParams();
            bool accepted = true; // single-client model: whoever connects first is accepted
            ack.accepted = accepted ? 1 : 0;
            ack.codec = VideoCodec::H264;
            ack.width = p.width; ack.height = p.height; ack.fps = p.fps;
            ack.audioEnabled = p.audioEnabled ? 1 : 0;
            ack.audioSampleRate = 48000;
            ack.audioChannels = 2;
            SendRaw(MessageType::HelloAck, &ack, sizeof(ack));
            break;
        }
        case MessageType::SetResolution:
        {
            if (header.length >= sizeof(SetResolutionPayload))
            {
                auto* req = reinterpret_cast<SetResolutionPayload*>(recvBuf.data());
                if (m_callbacks.onSetResolution) m_callbacks.onSetResolution(req->width, req->height, req->fps);
            }
            break;
        }
        case MessageType::Heartbeat:
        {
            if (header.length >= sizeof(HeartbeatPayload))
            {
                auto* ping = reinterpret_cast<HeartbeatPayload*>(recvBuf.data());
                if (!ping->isReply)
                {
                    HeartbeatPayload pong = *ping;
                    pong.isReply = 1;
                    SendRaw(MessageType::Heartbeat, &pong, sizeof(pong));
                }
            }
            break;
        }
        case MessageType::Goodbye:
            goto done;
        default:
            break; // unknown type: ignore and keep reading (forward compatible)
        }
    }

done:
    CloseClient();
    if (m_callbacks.onClientDisconnected) m_callbacks.onClientDisconnected();
}

void NetworkServer::CloseClient()
{
    std::lock_guard<std::mutex> lk(m_sendMutex);
    if (m_clientSocket != INVALID_SOCKET)
    {
        closesocket(m_clientSocket);
        m_clientSocket = INVALID_SOCKET;
    }
}

bool NetworkServer::SendRaw(MessageType type, const void* payload, uint32_t payloadLen)
{
    std::lock_guard<std::mutex> lk(m_sendMutex);
    if (m_clientSocket == INVALID_SOCKET) return false;

    FrameHeader header{ kMagic, static_cast<uint8_t>(type), payloadLen };
    if (send(m_clientSocket, (const char*)&header, sizeof(header), 0) != (int)sizeof(header)) return false;
    if (payloadLen > 0 && send(m_clientSocket, (const char*)payload, payloadLen, 0) != (int)payloadLen) return false;
    return true;
}

void NetworkServer::SendVideoFrame(uint64_t frameNumber, uint64_t qpcTimestamp, bool keyFrame, const std::vector<uint8_t>& annexB)
{
    if (annexB.empty()) return;
    std::vector<uint8_t> combined(sizeof(VideoFramePayload) + annexB.size());
    auto* hdr = reinterpret_cast<VideoFramePayload*>(combined.data());
    hdr->frameNumber = frameNumber;
    hdr->captureQpcTimestamp = qpcTimestamp;
    hdr->keyFrame = keyFrame ? 1 : 0;
    memcpy(combined.data() + sizeof(VideoFramePayload), annexB.data(), annexB.size());
    SendRaw(MessageType::VideoFrame, combined.data(), (uint32_t)combined.size());
}

void NetworkServer::SendAudioFrame(uint64_t qpcTimestamp, uint32_t sampleRate, uint8_t channels, const int16_t* pcm, size_t sampleCount)
{
    const size_t pcmBytes = sampleCount * sizeof(int16_t);
    std::vector<uint8_t> combined(sizeof(AudioFramePayload) + pcmBytes);
    auto* hdr = reinterpret_cast<AudioFramePayload*>(combined.data());
    hdr->captureQpcTimestamp = qpcTimestamp;
    hdr->sampleRate = sampleRate;
    hdr->channels = channels;
    hdr->bitsPerSample = 16;
    memcpy(combined.data() + sizeof(AudioFramePayload), pcm, pcmBytes);
    SendRaw(MessageType::AudioFrame, combined.data(), (uint32_t)combined.size());
}

void NetworkServer::DiscoveryResponderLoop()
{
    char name[64] = {};
    DWORD size = sizeof(name);
    GetComputerNameA(name, &size);

    while (m_running)
    {
        char buf[64];
        sockaddr_in from = {};
        int fromLen = sizeof(from);
        int got = recvfrom(m_discoverySocket, buf, sizeof(buf), 0, (sockaddr*)&from, &fromLen);
        if (got == (int)sizeof(DiscoveryRequest))
        {
            auto* req = reinterpret_cast<DiscoveryRequest*>(buf);
            if (req->magic == kDiscoveryMagic)
            {
                DiscoveryResponse resp = {};
                resp.magic = kDiscoveryMagic;
                resp.tcpPort = kDefaultPort;
                strncpy_s(resp.hostName, name, _TRUNCATE);
                sendto(m_discoverySocket, (const char*)&resp, sizeof(resp), 0, (sockaddr*)&from, fromLen);
            }
        }
    }
}

void NetworkServer::Stop()
{
    m_running = false;
    if (m_listenSocket != INVALID_SOCKET) { closesocket(m_listenSocket); m_listenSocket = INVALID_SOCKET; }
    if (m_discoverySocket != INVALID_SOCKET) { closesocket(m_discoverySocket); m_discoverySocket = INVALID_SOCKET; }
    CloseClient();
    if (m_acceptThread.joinable()) m_acceptThread.join();
    if (m_receiveThread.joinable()) m_receiveThread.join();
    if (m_discoveryThread.joinable()) m_discoveryThread.join();
    if (m_wsaInitialized) { WSACleanup(); m_wsaInitialized = false; }
}
