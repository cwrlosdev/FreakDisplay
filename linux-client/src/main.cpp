// main.cpp -- freakdisplay-client
//
// Renders the stream full-window and shows a small ImGui overlay for
// connection status/settings. Press F1 to toggle the overlay at any time;
// it also auto-hides a few seconds after a successful connection so the
// extended monitor behaves like one (not like an app chrome sitting on
// top of your desktop).

#include <SDL.h>
#include "imgui.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_sdlrenderer2.h"

#include "Config.h"
#include "Discovery.h"
#include "NetworkClient.h"
#include "VideoDecoder.h"
#include "Renderer.h"
#include "AudioPlayback.h"

#include <sys/stat.h>
#include <sys/types.h>
#include <cstdio>
#include <cstring>
#include <chrono>
#include <mutex>
#include <atomic>

using namespace FreakDisplay;

namespace
{
    ClientConfig g_config;
    NetworkClient g_netClient;
    VideoDecoder g_decoder;
    Renderer g_renderer;
    AudioPlayback g_audio;

    std::atomic<bool> g_connected{ false };
    std::atomic<bool> g_audioNegotiated{ false };
    std::mutex g_statusMutex;
    std::string g_statusText = "Procurando o Host na rede...";
    std::atomic<uint32_t> g_streamW{ 0 }, g_streamH{ 0 }, g_streamFps{ 0 };

    std::atomic<int> g_decodedFramesThisSecond{ 0 };
    std::atomic<float> g_observedFps{ 0 };

    bool g_showOverlay = true;
    Uint32 g_connectedSinceTicks = 0;

    // Set FREAKDISPLAY_DEBUG=1 in the environment to get connection/frame
    // diagnostics on stderr -- handy when troubleshooting "it won't connect"
    // or "it connects but shows nothing" on an unfamiliar network/GPU.
    bool g_debug = false;

    void EnsureConfigDir()
    {
        mkdir(ClientConfig::DefaultDir().c_str(), 0755);
    }
}

int main(int argc, char** argv)
{
    EnsureConfigDir();
    g_config.Load(ClientConfig::DefaultPath());
    g_debug = getenv("FREAKDISPLAY_DEBUG") != nullptr;

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0)
    {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    SDL_Window* window = SDL_CreateWindow("FreakDisplay",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1280, 720,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_SHOWN);
    if (!window)
    {
        fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        return 1;
    }

    if (!g_renderer.Initialize(window))
    {
        fprintf(stderr, "Renderer init failed: %s\n", SDL_GetError());
        return 1;
    }

    if (!g_decoder.Initialize())
    {
        fprintf(stderr, "Decoder init failed\n");
        return 1;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();
    ImGui::GetStyle().WindowRounding = 8.0f;
    ImGui::GetStyle().FrameRounding = 6.0f;
    ImGui_ImplSDL2_InitForSDLRenderer(window, g_renderer.Raw());
    ImGui_ImplSDLRenderer2_Init(g_renderer.Raw());

    NetworkClient::Callbacks cb;
    cb.onConnected = []()
    {
        g_connected = true;
        g_connectedSinceTicks = SDL_GetTicks();
        std::lock_guard<std::mutex> lk(g_statusMutex);
        g_statusText = "Conectado a " + g_netClient.CurrentHostIp();
        if (g_debug) fprintf(stderr, "[freakdisplay] conectado a %s\n", g_netClient.CurrentHostIp().c_str());
    };
    cb.onDisconnected = []()
    {
        g_connected = false;
        g_audioNegotiated = false;
        g_showOverlay = true;
        std::lock_guard<std::mutex> lk(g_statusMutex);
        g_statusText = "Reconectando...";
        if (g_debug) fprintf(stderr, "[freakdisplay] desconectado, tentando reconectar\n");
    };
    cb.onHelloAck = [](uint32_t w, uint32_t h, uint32_t fps, bool audioEnabled, uint32_t audioRate, uint8_t audioChannels)
    {
        g_streamW = w; g_streamH = h; g_streamFps = fps;
        if (g_debug) fprintf(stderr, "[freakdisplay] HelloAck: %ux%u @ %ufps audio=%d (%u Hz, %u ch)\n",
            w, h, fps, audioEnabled ? 1 : 0, audioRate, (unsigned)audioChannels);

        if (g_config.preferredWidth || g_config.preferredHeight || g_config.preferredFps)
        {
            g_netClient.RequestResolution(g_config.preferredWidth, g_config.preferredHeight, g_config.preferredFps);
        }

        if (audioEnabled && g_config.audioPlayback)
        {
            if (g_audio.Start(audioRate, audioChannels)) g_audioNegotiated = true;
        }
    };
    cb.onVideoFrame = [](const uint8_t* data, size_t len, uint64_t frameNumber, uint64_t, bool keyFrame)
    {
        if (g_debug) fprintf(stderr, "[freakdisplay] VideoFrame #%llu (%zu bytes, key=%d)\n",
            (unsigned long long)frameNumber, len, keyFrame ? 1 : 0);
        g_decoder.DecodeAnnexB(data, len, [](AVFrame* frame)
        {
            if (g_debug) fprintf(stderr, "[freakdisplay]   -> decodificado %dx%d format=%d\n", frame->width, frame->height, frame->format);
            g_renderer.UploadFrame(frame);
            g_decodedFramesThisSecond++;
        });
    };
    cb.onAudioFrame = [](const uint8_t* pcmBytes, size_t sampleCount, uint32_t, uint8_t)
    {
        if (g_audioNegotiated)
            g_audio.Push(reinterpret_cast<const int16_t*>(pcmBytes), sampleCount);
    };

    g_netClient.Start(g_config.hostIp, g_config.port, cb);

    bool running = true;
    char ipBuf[64]; snprintf(ipBuf, sizeof(ipBuf), "%s", g_config.hostIp.c_str());
    std::vector<DiscoveredHost> discovered;

    Uint32 lastFpsSampleTicks = SDL_GetTicks();

    while (running)
    {
        SDL_Event event;
        while (SDL_PollEvent(&event))
        {
            ImGui_ImplSDL2_ProcessEvent(&event);
            if (event.type == SDL_QUIT) running = false;
            if (event.type == SDL_KEYDOWN)
            {
                if (event.key.keysym.sym == SDLK_F1) g_showOverlay = !g_showOverlay;
                if (event.key.keysym.sym == SDLK_F11)
                {
                    Uint32 flags = SDL_GetWindowFlags(window);
                    SDL_SetWindowFullscreen(window, (flags & SDL_WINDOW_FULLSCREEN_DESKTOP) ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
                }
                if (event.key.keysym.sym == SDLK_ESCAPE && (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN_DESKTOP))
                    SDL_SetWindowFullscreen(window, 0);
            }
        }

        // Auto-hide the overlay a few seconds after connecting, so the
        // extended monitor reads as a monitor, not an app window.
        if (g_connected && g_showOverlay && SDL_GetTicks() - g_connectedSinceTicks > 4000)
            g_showOverlay = false;

        Uint32 now = SDL_GetTicks();
        if (now - lastFpsSampleTicks >= 1000)
        {
            g_observedFps = g_decodedFramesThisSecond.exchange(0) * 1000.0f / (now - lastFpsSampleTicks);
            lastFpsSampleTicks = now;
        }

        ImGui_ImplSDLRenderer2_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();

        if (g_showOverlay)
        {
            ImGui::SetNextWindowPos(ImVec2(16, 16), ImGuiCond_FirstUseEver);
            ImGui::SetNextWindowSize(ImVec2(360, 0), ImGuiCond_FirstUseEver);
            ImGui::Begin("FreakDisplay", nullptr, ImGuiWindowFlags_NoCollapse);

            {
                std::lock_guard<std::mutex> lk(g_statusMutex);
                if (g_connected)
                    ImGui::TextColored(ImVec4(0.3f, 0.9f, 0.3f, 1), "%s", g_statusText.c_str());
                else
                    ImGui::TextColored(ImVec4(0.95f, 0.7f, 0.2f, 1), "%s", g_statusText.c_str());
            }

            ImGui::Text("Stream: %ux%u @ %u FPS (recebendo %.1f)", g_streamW.load(), g_streamH.load(), g_streamFps.load(), g_observedFps.load());
            ImGui::Text("Decodificação: %s", g_decoder.IsHardwareAccelerated() ? "VAAPI (GPU)" : "Software (CPU)");

            ImGui::Separator();
            ImGui::InputText("IP do Host (vazio = automático)", ipBuf, sizeof(ipBuf));

            if (ImGui::Button("Procurar na rede"))
                discovered = DiscoverHosts(1500);

            for (auto& h : discovered)
            {
                char label[128];
                snprintf(label, sizeof(label), "%s (%s)", h.ip.c_str(), h.name.c_str());
                if (ImGui::Selectable(label))
                    snprintf(ipBuf, sizeof(ipBuf), "%s", h.ip.c_str());
            }

            ImGui::Spacing();
            if (ImGui::Button("Reconectar agora", ImVec2(160, 32)))
            {
                g_config.hostIp = ipBuf;
                g_netClient.Stop();
                g_netClient.Start(g_config.hostIp, g_config.port, cb);
                g_config.Save(ClientConfig::DefaultPath());
            }

            bool audioPref = g_config.audioPlayback;
            if (ImGui::Checkbox("Reproduzir áudio", &audioPref))
            {
                g_config.audioPlayback = audioPref;
                g_config.Save(ClientConfig::DefaultPath());
            }

            ImGui::TextDisabled("F1: mostrar/ocultar   F11: tela cheia");
            ImGui::End();
        }

        ImGui::Render();
        g_renderer.Present();
        ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), g_renderer.Raw());
        SDL_RenderPresent(g_renderer.Raw());
    }

    g_config.Save(ClientConfig::DefaultPath());
    g_netClient.Stop();
    g_audio.Stop();

    ImGui_ImplSDLRenderer2_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();

    g_decoder.Shutdown();
    g_renderer.Shutdown();
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
