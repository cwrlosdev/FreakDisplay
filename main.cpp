// main.cpp -- FreakDisplayHost.exe
//
// IMPORTANT: this process must run elevated (Administrator). SwDeviceCreate
// (DeviceController.h) creates a PnP device node, which requires admin
// rights. Mark this in the project's manifest (see docs/BUILD_WINDOWS.md)
// with <requestedExecutionLevel level="requireAdministrator" .../> so
// Windows prompts for elevation automatically instead of failing silently.

#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <SDL_opengl.h>
#include "imgui.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_opengl3.h"

#include "DeviceController.h"
#include "SharedFrameReader.h"
#include "Encoder.h"
#include "ColorConvert.h"
#include "NetworkServer.h"
#include "AudioCapture.h"
#include "Config.h"

#include <atomic>
#include <thread>
#include <mutex>
#include <string>
#include <cstdio>
#include <algorithm>
#include <windows.h>
#include <shlobj.h>

using namespace FreakDisplay;

namespace
{
    DeviceController g_deviceController;
    SharedFrameReader g_frameReader;
    H264Encoder g_encoder;
    NetworkServer g_networkServer;
    AudioCapture g_audioCapture;
    HostConfig g_config;

    std::thread g_pumpThread;
    std::atomic<bool> g_pumping{ false };
    std::atomic<bool> g_resolutionDirty{ false };

    std::mutex g_statusMutex;
    std::string g_statusClientIp;
    std::atomic<bool> g_clientConnected{ false };
    std::atomic<uint32_t> g_observedNativeWidth{ 0 };
    std::atomic<uint32_t> g_observedNativeHeight{ 0 };
    std::atomic<float> g_observedFps{ 0 };

    // Resolution presets for the UI combo box. "Nativa" (index 0) streams
    // at whatever resolution the virtual monitor currently is (no scaling
    // pass at all, lowest CPU cost, best quality) -- see Driver.cpp's
    // s_DefaultModes comment for why this is independent from the virtual
    // monitor's own resolution.
    struct Preset { const char* label; uint32_t w, h; };
    const Preset kPresets[] = {
        { "Nativa", 0, 0 },
        { "1920x1080", 1920, 1080 },
        { "1600x900", 1600, 900 },
        { "1280x720", 1280, 720 },
        { "960x540", 960, 540 },
    };
    int g_presetIndex = 0;
    int g_fpsCapIndex = 1; // 0=30, 1=60
    const int kFpsOptions[] = { 30, 60 };

    void PumpLoop()
    {
        ReadFrame frame;
        bool encoderReady = false;
        LARGE_INTEGER qpcFreq; QueryPerformanceFrequency(&qpcFreq);
        LARGE_INTEGER lastEncodeTime = {};
        LARGE_INTEGER lastFpsSample = {};
        uint32_t framesSinceSample = 0;

        std::vector<uint8_t> yPlane, uvPlane;

        while (g_pumping)
        {
            if (!g_frameReader.TryReadLatest(100, frame))
                continue;

            g_observedNativeWidth = frame.width;
            g_observedNativeHeight = frame.height;

            uint32_t targetW = kPresets[g_presetIndex].w ? kPresets[g_presetIndex].w : frame.width;
            uint32_t targetH = kPresets[g_presetIndex].h ? kPresets[g_presetIndex].h : frame.height;
            targetW = (std::min)(targetW, frame.width);
            targetH = (std::min)(targetH, frame.height);
            targetW &= ~1u; targetH &= ~1u; // H.264 wants even dimensions

            uint32_t targetFps = kFpsOptions[g_fpsCapIndex];

            if (!encoderReady || g_resolutionDirty)
            {
                g_resolutionDirty = false;
                if (!g_encoder.Initialize(targetW, targetH, targetFps))
                {
                    // Encoder init failed (no suitable MFT at all -- very
                    // rare, but fail loudly rather than silently dropping
                    // every frame forever).
                    std::lock_guard<std::mutex> lk(g_statusMutex);
                    g_statusClientIp = "ERRO: falha ao iniciar o codificador H.264";
                    Sleep(1000);
                    continue;
                }
                NetworkServer::StreamParams p;
                p.width = targetW; p.height = targetH; p.fps = targetFps;
                p.audioEnabled = g_config.audioEnabled;
                g_networkServer.SetStreamParams(p);
                encoderReady = true;

                yPlane.resize(static_cast<size_t>(targetW) * targetH);
                uvPlane.resize(static_cast<size_t>(targetW) * targetH / 2);
            }

            // FPS cap: drop this frame if we encoded one too recently.
            LARGE_INTEGER now; QueryPerformanceCounter(&now);
            double msSinceLast = lastEncodeTime.QuadPart
                ? (double)(now.QuadPart - lastEncodeTime.QuadPart) * 1000.0 / qpcFreq.QuadPart
                : 1e9;
            if (msSinceLast < (1000.0 / targetFps) * 0.95)
                continue;
            lastEncodeTime = now;

            ConvertAndScaleBGRAToNV12(frame.pixels, frame.strideBytes, frame.width, frame.height,
                                      yPlane.data(), uvPlane.data(), targetW, targetH);

            std::vector<uint8_t> annexB;
            bool isKey = false;
            if (g_encoder.EncodeFrame(yPlane.data(), targetW, uvPlane.data(), targetW, frame.qpcTimestamp, annexB, isKey))
            {
                if (!annexB.empty())
                    g_networkServer.SendVideoFrame(frame.frameNumber, frame.qpcTimestamp, isKey, annexB);
            }

            framesSinceSample++;
            double msSinceSample = lastFpsSample.QuadPart
                ? (double)(now.QuadPart - lastFpsSample.QuadPart) * 1000.0 / qpcFreq.QuadPart
                : 0;
            if (msSinceSample > 1000.0)
            {
                g_observedFps = framesSinceSample * 1000.0f / (float)msSinceSample;
                framesSinceSample = 0;
                lastFpsSample = now;
            }
        }
    }

    void StartSession()
    {
        if (g_pumping) return;

        g_deviceController.Start([](bool ok, HRESULT hr)
        {
            std::lock_guard<std::mutex> lk(g_statusMutex);
            g_statusClientIp = ok ? "Monitor virtual criado." :
                ("Falha ao criar o monitor virtual (HRESULT 0x" + std::to_string((unsigned)hr) + "). Rode como Administrador e confira se o driver foi instalado (docs/BUILD_WINDOWS.md).");
        });

        if (!g_frameReader.Open())
        {
            std::lock_guard<std::mutex> lk(g_statusMutex);
            g_statusClientIp = "Falha ao abrir a memória compartilhada com o driver.";
            return;
        }

        NetworkServer::Callbacks cb;
        cb.onClientConnected = [](const std::string& ip)
        {
            std::lock_guard<std::mutex> lk(g_statusMutex);
            g_statusClientIp = ip;
            g_clientConnected = true;
            g_encoder.RequestKeyFrame();
        };
        cb.onClientDisconnected = []()
        {
            std::lock_guard<std::mutex> lk(g_statusMutex);
            g_statusClientIp.clear();
            g_clientConnected = false;
        };
        cb.onSetResolution = [](uint32_t w, uint32_t h, uint32_t fps)
        {
            // Client asked for a different resolution/fps than our current
            // preset -- honor it by finding (or defaulting to) the closest
            // preset and marking the encoder for re-init on the pump thread.
            for (int i = 0; i < (int)std::size(kPresets); i++)
            {
                if (kPresets[i].w == w && kPresets[i].h == h) { g_presetIndex = i; break; }
            }
            for (int i = 0; i < (int)std::size(kFpsOptions); i++)
            {
                if ((uint32_t)kFpsOptions[i] == fps) { g_fpsCapIndex = i; break; }
            }
            g_resolutionDirty = true;
        };

        g_networkServer.Start(g_config.listenPort, cb);

        if (g_config.audioEnabled)
        {
            g_audioCapture.Start([](const int16_t* pcm, size_t count, uint32_t rate, uint8_t channels)
            {
                if (g_networkServer.HasClient())
                {
                    LARGE_INTEGER qpc; QueryPerformanceCounter(&qpc);
                    g_networkServer.SendAudioFrame(qpc.QuadPart, rate, channels, pcm, count);
                }
            });
        }

        g_pumping = true;
        g_pumpThread = std::thread(PumpLoop);
    }

    void StopSession()
    {
        g_pumping = false;
        if (g_pumpThread.joinable()) g_pumpThread.join();
        g_audioCapture.Stop();
        g_networkServer.Stop();
        g_frameReader.Close();
        g_deviceController.Stop();
        g_encoder.Shutdown();
        g_clientConnected = false;
        std::lock_guard<std::mutex> lk(g_statusMutex);
        g_statusClientIp.clear();
    }
}

int main(int, char**)
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    {
        char appDataPath[MAX_PATH];
        if (SHGetFolderPathA(nullptr, CSIDL_APPDATA, nullptr, 0, appDataPath) == S_OK)
        {
            std::string dir = std::string(appDataPath) + "\\FreakDisplay";
            CreateDirectoryA(dir.c_str(), nullptr);
            g_config.Load(dir + "\\host.cfg");
        }
    }

    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) return 1;

    const char* glsl_version = "#version 130";
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);

    SDL_Window* window = SDL_CreateWindow("FreakDisplay Host",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 480, 420,
        SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
    SDL_GLContext glContext = SDL_GL_CreateContext(window);
    SDL_GL_MakeCurrent(window, glContext);
    SDL_GL_SetSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 8.0f;
    style.FrameRounding = 6.0f;
    style.GrabRounding = 6.0f;

    ImGui_ImplSDL2_InitForOpenGL(window, glContext);
    ImGui_ImplOpenGL3_Init(glsl_version);

    bool running = true;
    bool sessionActive = false;
    char portBuf[16]; snprintf(portBuf, sizeof(portBuf), "%u", g_config.listenPort);

    while (running)
    {
        SDL_Event event;
        while (SDL_PollEvent(&event))
        {
            ImGui_ImplSDL2_ProcessEvent(&event);
            if (event.type == SDL_QUIT) running = false;
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();

        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
        ImGui::Begin("FreakDisplayHost", nullptr,
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar);

        ImGui::TextUnformatted("FreakDisplay Host");
        ImGui::Separator();

        ImGui::InputText("Porta", portBuf, sizeof(portBuf), sessionActive ? ImGuiInputTextFlags_ReadOnly : 0);

        ImGui::Combo("Resolução de envio", &g_presetIndex,
            [](void*, int idx, const char** out) { *out = kPresets[idx].label; return true; },
            nullptr, (int)std::size(kPresets));

        const char* fpsLabels[] = { "30 FPS", "60 FPS" };
        ImGui::Combo("FPS alvo", &g_fpsCapIndex, fpsLabels, (int)std::size(fpsLabels));

        bool audio = g_config.audioEnabled;
        if (ImGui::Checkbox("Transmitir áudio", &audio)) g_config.audioEnabled = audio;

        ImGui::Spacing();

        if (!sessionActive)
        {
            if (ImGui::Button("Conectar", ImVec2(120, 36)))
            {
                g_config.listenPort = (uint16_t)atoi(portBuf);
                StartSession();
                sessionActive = true;
            }
        }
        else
        {
            if (ImGui::Button("Desconectar", ImVec2(120, 36)))
            {
                StopSession();
                sessionActive = false;
            }
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Text("Monitor virtual nativo: %ux%u", g_observedNativeWidth.load(), g_observedNativeHeight.load());
        ImGui::Text("FPS codificando: %.1f", g_observedFps.load());
        ImGui::Text("Codificador: %s", g_encoder.IsHardwareAccelerated() ? "Hardware (GPU)" : "Software (CPU)");
        {
            std::lock_guard<std::mutex> lk(g_statusMutex);
            if (g_clientConnected)
                ImGui::TextColored(ImVec4(0.3f, 0.9f, 0.3f, 1), "Cliente conectado: %s", g_statusClientIp.c_str());
            else
                ImGui::TextUnformatted(g_statusClientIp.empty() ? "Aguardando cliente Linux..." : g_statusClientIp.c_str());
        }

        ImGui::End();
        ImGui::Render();

        glViewport(0, 0, (int)ImGui::GetIO().DisplaySize.x, (int)ImGui::GetIO().DisplaySize.y);
        glClearColor(0.08f, 0.08f, 0.10f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        SDL_GL_SwapWindow(window);
    }

    if (sessionActive) StopSession();

    {
        char appDataPath[MAX_PATH];
        if (SHGetFolderPathA(nullptr, CSIDL_APPDATA, nullptr, 0, appDataPath) == S_OK)
            g_config.Save(std::string(appDataPath) + "\\FreakDisplay\\host.cfg");
    }

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
    SDL_GL_DeleteContext(glContext);
    SDL_DestroyWindow(window);
    SDL_Quit();
    CoUninitialize();
    return 0;
}
