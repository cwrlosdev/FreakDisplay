#include "Encoder.h"
#include <mferror.h>
#include <codecapi.h>
#include <icodecapi.h>
#include <vector>

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "mf.lib")

using namespace FreakDisplay;
using Microsoft::WRL::ComPtr;

namespace
{
    // Small RAII helper: MF buffers must be Lock()'d/Unlock()'d, not just memcpy'd into.
    struct ScopedBufferLock
    {
        IMFMediaBuffer* buffer;
        BYTE* data = nullptr;
        DWORD maxLen = 0, curLen = 0;
        ScopedBufferLock(IMFMediaBuffer* b) : buffer(b) { buffer->Lock(&data, &maxLen, &curLen); }
        ~ScopedBufferLock() { buffer->Unlock(); }
    };
}

bool H264Encoder::TryCreateTransform(bool hardwareOnly)
{
    MFT_REGISTER_TYPE_INFO outType = { MFMediaType_Video, MFVideoFormat_H264 };

    IMFActivate** activateArray = nullptr;
    UINT32 count = 0;

    UINT32 flags = MFT_ENUM_FLAG_SORTANDFILTER | (hardwareOnly ? MFT_ENUM_FLAG_HARDWARE : MFT_ENUM_FLAG_SYNCMFT);

    HRESULT hr = MFTEnumEx(MFT_CATEGORY_VIDEO_ENCODER, flags, nullptr, &outType, &activateArray, &count);
    if (FAILED(hr) || count == 0)
    {
        if (activateArray) CoTaskMemFree(activateArray);
        return false;
    }

    hr = activateArray[0]->ActivateObject(IID_PPV_ARGS(&m_transform));
    for (UINT32 i = 0; i < count; i++) activateArray[i]->Release();
    CoTaskMemFree(activateArray);

    if (FAILED(hr)) return false;

    m_isHardware = hardwareOnly;
    return true;
}

bool H264Encoder::ConfigureTypes(uint32_t width, uint32_t height, uint32_t fps, int32_t bitrateBps)
{
    if (bitrateBps <= 0)
    {
        // Rough default: ~0.1 bits/pixel/frame at the target fps, which
        // lands around 4 Mbps for 1080p60 and 1.5 Mbps for 720p60 -- fine
        // for a LAN link and a reasonable starting point for most content.
        bitrateBps = static_cast<int32_t>(width * height * fps * 0.10);
        bitrateBps = (std::max)(500000, (std::min)(bitrateBps, 20000000));
    }

    ComPtr<IMFMediaType> outputType;
    MFCreateMediaType(&outputType);
    outputType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    outputType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    outputType->SetUINT32(MF_MT_AVG_BITRATE, bitrateBps);
    MFSetAttributeSize(outputType.Get(), MF_MT_FRAME_SIZE, width, height);
    MFSetAttributeRatio(outputType.Get(), MF_MT_FRAME_RATE, fps, 1);
    outputType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    outputType->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_Main);

    HRESULT hr = m_transform->SetOutputType(m_outputStreamId, outputType.Get(), 0);
    if (FAILED(hr)) return false;

    ComPtr<IMFMediaType> inputType;
    MFCreateMediaType(&inputType);
    inputType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    inputType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
    MFSetAttributeSize(inputType.Get(), MF_MT_FRAME_SIZE, width, height);
    MFSetAttributeRatio(inputType.Get(), MF_MT_FRAME_RATE, fps, 1);
    inputType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    inputType->SetUINT32(MF_MT_DEFAULT_STRIDE, width);

    hr = m_transform->SetInputType(m_inputStreamId, inputType.Get(), 0);
    if (FAILED(hr)) return false;

    // Try to enable low-latency mode if the MFT supports ICodecAPI (most
    // hardware encoders do); harmless no-op if it doesn't.
    ComPtr<ICodecAPI> codecApi;
    if (SUCCEEDED(m_transform->QueryInterface(IID_PPV_ARGS(&codecApi))))
    {
        VARIANT v; VariantInit(&v);
        v.vt = VT_BOOL; v.boolVal = VARIANT_TRUE;
        codecApi->SetValue(&CODECAPI_AVLowLatencyMode, &v);

        VARIANT rc; VariantInit(&rc);
        rc.vt = VT_UI4; rc.ulVal = eAVEncCommonRateControlMode_CBR;
        codecApi->SetValue(&CODECAPI_AVEncCommonRateControlMode, &rc);
    }

    MFT_OUTPUT_STREAM_INFO outInfo = {};
    m_transform->GetOutputStreamInfo(m_outputStreamId, &outInfo);
    m_outputProvidesSamples = (outInfo.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES)) != 0;

    hr = m_transform->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0);
    m_transform->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
    m_transform->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);

    return true;
}

bool H264Encoder::Initialize(uint32_t width, uint32_t height, uint32_t fps, int32_t bitrateBps)
{
    Shutdown();

    HRESULT hr = MFStartup(MF_VERSION);
    if (FAILED(hr)) return false;
    m_mfStarted = true;

    m_width = width; m_height = height; m_fps = fps;
    m_frameDuration100ns = 10'000'000LL / (std::max<uint32_t>)(1, fps);
    m_nextTimestamp100ns = 0;

    // Enumerate stream IDs (most encoder MFTs are fixed 0/0, but query to be safe)
    DWORD inCount = 0, outCount = 0;
    m_transform.Reset();

    bool created = TryCreateTransform(/*hardwareOnly=*/true);
    if (!created) created = TryCreateTransform(/*hardwareOnly=*/false);
    if (!created) { Shutdown(); return false; }

    DWORD inIds[1] = { 0 }, outIds[1] = { 0 };
    if (SUCCEEDED(m_transform->GetStreamIDs(1, inIds, 1, outIds)))
    {
        m_inputStreamId = inIds[0];
        m_outputStreamId = outIds[0];
    }

    if (!ConfigureTypes(width, height, fps, bitrateBps)) { Shutdown(); return false; }

    m_forceKeyFrameNext = true; // first frame must be a keyframe
    return true;
}

void H264Encoder::Shutdown()
{
    if (m_transform)
    {
        m_transform->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
        m_transform->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0);
        m_transform.Reset();
    }
    if (m_mfStarted) { MFShutdown(); m_mfStarted = false; }
}

bool H264Encoder::EncodeFrame(const uint8_t* yPlane, uint32_t yStride,
                               const uint8_t* uvPlane, uint32_t uvStride,
                               uint64_t /*qpcTimestamp*/,
                               std::vector<uint8_t>& outAnnexB, bool& outIsKeyFrame)
{
    outAnnexB.clear();
    outIsKeyFrame = false;
    if (!m_transform) return false;

    const DWORD ySize = yStride * m_height;
    const DWORD uvSize = uvStride * (m_height / 2);
    const DWORD total = ySize + uvSize;

    ComPtr<IMFMediaBuffer> buffer;
    HRESULT hr = MFCreateMemoryBuffer(total, &buffer);
    if (FAILED(hr)) return false;

    {
        ScopedBufferLock lock(buffer.Get());
        if (!lock.data) return false;
        memcpy(lock.data, yPlane, ySize);
        memcpy(lock.data + ySize, uvPlane, uvSize);
    }
    buffer->SetCurrentLength(total);

    ComPtr<IMFSample> sample;
    MFCreateSample(&sample);
    sample->AddBuffer(buffer.Get());
    sample->SetSampleTime(m_nextTimestamp100ns);
    sample->SetSampleDuration(m_frameDuration100ns);
    m_nextTimestamp100ns += m_frameDuration100ns;

    if (m_forceKeyFrameNext)
    {
        ComPtr<ICodecAPI> codecApi;
        if (SUCCEEDED(m_transform->QueryInterface(IID_PPV_ARGS(&codecApi))))
        {
            VARIANT v; VariantInit(&v); v.vt = VT_UI4; v.ulVal = 1;
            codecApi->SetValue(&CODECAPI_AVEncVideoForceKeyFrame, &v);
        }
        m_forceKeyFrameNext = false;
    }

    hr = m_transform->ProcessInput(m_inputStreamId, sample.Get(), 0);
    if (FAILED(hr) && hr != MF_E_NOTACCEPTING) return false;

    // Drain any/all output samples currently available.
    for (;;)
    {
        MFT_OUTPUT_DATA_BUFFER outBuf = {};
        ComPtr<IMFSample> outSample;
        if (!m_outputProvidesSamples)
        {
            MFT_OUTPUT_STREAM_INFO info = {};
            m_transform->GetOutputStreamInfo(m_outputStreamId, &info);
            ComPtr<IMFMediaBuffer> outMediaBuffer;
            MFCreateMemoryBuffer((std::max<DWORD>)(info.cbSize, total), &outMediaBuffer);
            MFCreateSample(&outSample);
            outSample->AddBuffer(outMediaBuffer.Get());
            outBuf.pSample = outSample.Get();
        }
        outBuf.dwStreamID = m_outputStreamId;

        DWORD status = 0;
        HRESULT hrOut = m_transform->ProcessOutput(0, 1, &outBuf, &status);

        if (hrOut == MF_E_TRANSFORM_NEED_MORE_INPUT)
        {
            break; // normal: encoder is buffering, nothing ready yet
        }
        if (hrOut == MF_E_TRANSFORM_STREAM_CHANGE)
        {
            // Output type changed (rare mid-stream); re-negotiate once.
            ComPtr<IMFMediaType> newType;
            if (SUCCEEDED(m_transform->GetOutputAvailableType(m_outputStreamId, 0, &newType)))
            {
                m_transform->SetOutputType(m_outputStreamId, newType.Get(), 0);
            }
            continue;
        }
        if (FAILED(hrOut)) break;

        ComPtr<IMFSample> produced = m_outputProvidesSamples ? ComPtr<IMFSample>(outBuf.pSample) : outSample;
        if (outBuf.pEvents) outBuf.pEvents->Release();

        if (produced)
        {
            ComPtr<IMFMediaBuffer> outMediaBuf;
            if (SUCCEEDED(produced->ConvertToContiguousBuffer(&outMediaBuf)))
            {
                ScopedBufferLock lock(outMediaBuf.Get());
                if (lock.data && lock.curLen > 0)
                {
                    size_t writeOffset = outAnnexB.size();
                    outAnnexB.resize(writeOffset + lock.curLen);
                    memcpy(outAnnexB.data() + writeOffset, lock.data, lock.curLen);

                    UINT32 cleanPoint = 0;
                    produced->GetUINT32(MFSampleExtension_CleanPoint, &cleanPoint);
                    if (cleanPoint) outIsKeyFrame = true;
                }
            }
            if (m_outputProvidesSamples && outBuf.pSample) outBuf.pSample->Release();
        }
    }

    return true;
}
