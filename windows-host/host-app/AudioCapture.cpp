#include "AudioCapture.h"
#include <avrt.h>
#include <algorithm>

#pragma comment(lib, "avrt.lib")

using namespace FreakDisplay;
using Microsoft::WRL::ComPtr;

namespace
{
    // {00000003-0000-0010-8000-00AA00389B71} -- the standard WAVEFORMATEXTENSIBLE
    // SubFormat GUID for IEEE float, derived from WAVE_FORMAT_IEEE_FLOAT (3) by
    // Microsoft's documented GUID-from-format-tag pattern. Defined locally
    // instead of relying on <mmreg.h>'s KSDATAFORMAT_SUBTYPE_IEEE_FLOAT, which
    // needs an extra INITGUID dance to actually link -- this way it just works.
    const GUID kSubtypeIeeeFloat = { 0x00000003, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 } };
}

static int16_t FloatToPcm16(float f)
{
    f = f < -1.0f ? -1.0f : (f > 1.0f ? 1.0f : f);
    return static_cast<int16_t>(f * 32767.0f);
}

bool AudioCapture::Start(PcmCallback callback)
{
    if (m_running) return true;
    m_callback = std::move(callback);

    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&m_enumerator));
    if (FAILED(hr)) return false;

    hr = m_enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &m_device);
    if (FAILED(hr)) return false;

    hr = m_device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &m_audioClient);
    if (FAILED(hr)) return false;

    hr = m_audioClient->GetMixFormat(&m_mixFormat);
    if (FAILED(hr)) return false;

    // 20ms buffer: small enough to keep latency low, large enough to avoid
    // excessive wakeups on a weak machine (not a concern on the Windows
    // side, but no reason to be wasteful).
    REFERENCE_TIME bufferDuration = 20 * 10'000; // 100ns units
    hr = m_audioClient->Initialize(
        AUDCLNT_SHAREMODE_SHARED,
        AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
        bufferDuration, 0, m_mixFormat, nullptr);
    if (FAILED(hr)) return false;

    hr = m_audioClient->GetService(IID_PPV_ARGS(&m_captureClient));
    if (FAILED(hr)) return false;

    hr = m_audioClient->Start();
    if (FAILED(hr)) return false;

    m_running = true;
    m_thread = std::thread(&AudioCapture::ThreadProc, this);
    return true;
}

void AudioCapture::ThreadProc()
{
    DWORD avTask = 0;
    HANDLE avHandle = AvSetMmThreadCharacteristicsW(L"Pro Audio", &avTask);

    std::vector<int16_t> pcmScratch;
    const bool isFloat = (m_mixFormat->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) ||
        (m_mixFormat->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
         IsEqualGUID(reinterpret_cast<WAVEFORMATEXTENSIBLE*>(m_mixFormat)->SubFormat, kSubtypeIeeeFloat));

    while (m_running)
    {
        UINT32 packetFrames = 0;
        if (FAILED(m_captureClient->GetNextPacketSize(&packetFrames))) break;

        if (packetFrames == 0)
        {
            Sleep(5);
            continue;
        }

        BYTE* data = nullptr;
        DWORD flags = 0;
        UINT32 framesAvailable = 0;
        if (FAILED(m_captureClient->GetBuffer(&data, &framesAvailable, &flags, nullptr, nullptr))) break;

        const uint32_t channels = m_mixFormat->nChannels;
        const size_t sampleCount = static_cast<size_t>(framesAvailable) * channels;
        pcmScratch.resize(sampleCount);

        if (flags & AUDCLNT_BUFFERFLAGS_SILENT)
        {
            std::fill(pcmScratch.begin(), pcmScratch.end(), int16_t(0));
        }
        else if (isFloat)
        {
            const float* src = reinterpret_cast<const float*>(data);
            for (size_t i = 0; i < sampleCount; i++) pcmScratch[i] = FloatToPcm16(src[i]);
        }
        else if (m_mixFormat->wBitsPerSample == 16)
        {
            memcpy(pcmScratch.data(), data, sampleCount * sizeof(int16_t));
        }
        else
        {
            // Unsupported mix format (rare): skip rather than send garbage.
            m_captureClient->ReleaseBuffer(framesAvailable);
            continue;
        }

        if (m_callback)
        {
            m_callback(pcmScratch.data(), sampleCount, m_mixFormat->nSamplesPerSec, static_cast<uint8_t>(channels));
        }

        m_captureClient->ReleaseBuffer(framesAvailable);
    }

    if (avHandle) AvRevertMmThreadCharacteristics(avHandle);
}

void AudioCapture::Stop()
{
    m_running = false;
    if (m_thread.joinable()) m_thread.join();
    if (m_audioClient) m_audioClient->Stop();
    if (m_mixFormat) { CoTaskMemFree(m_mixFormat); m_mixFormat = nullptr; }
    m_captureClient.Reset();
    m_audioClient.Reset();
    m_device.Reset();
    m_enumerator.Reset();
}
