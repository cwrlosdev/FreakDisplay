#pragma once
// AudioCapture.h
//
// Captures the Windows default audio output via WASAPI loopback -- this is
// what lets FreakDisplay optionally stream "whatever the PC is currently
// playing on the virtual monitor" without any application-specific hooks.
// Windows' loopback mix format is almost always 32-bit float (WAVE_FORMAT_
// EXTENSIBLE / IEEE float) at the device's native sample rate, so this
// class converts to interleaved 16-bit PCM before handing data to the
// caller, matching AudioFramePayload::bitsPerSample == 16 in Protocol.h.

#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <wrl/client.h>
#include <functional>
#include <thread>
#include <atomic>
#include <vector>

namespace FreakDisplay
{
    class AudioCapture
    {
    public:
        // Called from the capture thread with interleaved 16-bit PCM.
        using PcmCallback = std::function<void(const int16_t* samples, size_t sampleCount, uint32_t sampleRate, uint8_t channels)>;

        bool Start(PcmCallback callback);
        void Stop();
        ~AudioCapture() { Stop(); }

    private:
        void ThreadProc();

        Microsoft::WRL::ComPtr<IMMDeviceEnumerator> m_enumerator;
        Microsoft::WRL::ComPtr<IMMDevice> m_device;
        Microsoft::WRL::ComPtr<IAudioClient> m_audioClient;
        Microsoft::WRL::ComPtr<IAudioCaptureClient> m_captureClient;

        WAVEFORMATEX* m_mixFormat = nullptr;
        std::thread m_thread;
        std::atomic<bool> m_running{ false };
        PcmCallback m_callback;
    };
}
