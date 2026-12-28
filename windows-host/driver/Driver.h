#pragma once
// Driver.h
//
// FreakDisplayIdd: an Indirect Display Driver (IddCx) that creates ONE real
// Windows monitor object, which the OS then treats exactly like any other
// extended display (separate desktop area, own Display Settings entry, its
// own DPI/scale, games/apps can target it directly) -- never a mirror.
//
// This file is a deliberately close adaptation of Microsoft's own public
// sample (microsoft/Windows-driver-samples, video/IndirectDisplay), because
// IddCx is a narrow, easy-to-get-subtly-wrong API surface and Microsoft's
// sample is the authoritative reference for correct DDI callback wiring.
// Changes from the sample:
//   * IDD_SAMPLE_MONITOR_COUNT -> 1 (we want exactly one virtual monitor,
//     not the sample's multi-monitor demo).
//   * No hard-coded EDID: we report default (EDID-less) monitor modes, which
//     is simpler and fully functional; Windows will label the monitor
//     "Generic Non-PnP Monitor" rather than a custom branded name. A custom
//     EDID (with correct checksum) is a reasonable follow-up polish item.
//   * SwapChainProcessor::RunCore copies each frame into the shared-memory
//     ring (SharedFrameWriter) instead of discarding it -- see
//     shared/SharedFrameLayout.h for why this hand-off exists.
//   * WPP tracing replaced with plain OutputDebugString logging (Trace.h).

#define NOMINMAX
#include <windows.h>
#include <bugcodes.h>
#include <wudfwdm.h>
#include <wdf.h>
#include <iddcx.h>

#include <dxgi1_5.h>
#include <d3d11_2.h>
#include <avrt.h>
#include <wrl.h>

#include <memory>
#include <vector>

#include "Trace.h"
#include "SharedFrameWriter.h"

namespace Microsoft { namespace WRL { namespace Wrappers {
    typedef HandleT<HandleTraits::HANDLENullTraits> Thread;
} } }

namespace FreakDisplay
{
    struct DefaultMonitorMode { DWORD Width; DWORD Height; DWORD VSync; };

    /// Manages the creation and lifetime of a Direct3D render device for the
    /// GPU the OS picked to render frames destined for our swap-chain.
    struct Direct3DDevice
    {
        Direct3DDevice(LUID AdapterLuid);
        Direct3DDevice();
        HRESULT Init();

        LUID AdapterLuid;
        Microsoft::WRL::ComPtr<IDXGIFactory5> DxgiFactory;
        Microsoft::WRL::ComPtr<IDXGIAdapter1> Adapter;
        Microsoft::WRL::ComPtr<ID3D11Device> Device;
        Microsoft::WRL::ComPtr<ID3D11DeviceContext> DeviceContext;
    };

    /// Owns a dedicated thread that drains frames from one indirect
    /// swap-chain and forwards them to the shared-memory ring.
    class SwapChainProcessor
    {
    public:
        SwapChainProcessor(IDDCX_SWAPCHAIN hSwapChain, std::shared_ptr<Direct3DDevice> Device, HANDLE NewFrameEvent);
        ~SwapChainProcessor();

    private:
        static DWORD CALLBACK RunThread(LPVOID Argument);
        void Run();
        void RunCore();

        // Lazily (re)creates the CPU-readable staging texture when the
        // swap-chain's resolution changes.
        bool EnsureStagingTexture(UINT width, UINT height);

        IDDCX_SWAPCHAIN m_hSwapChain;
        std::shared_ptr<Direct3DDevice> m_Device;
        HANDLE m_hAvailableBufferEvent;
        Microsoft::WRL::Wrappers::Thread m_hThread;
        Microsoft::WRL::Wrappers::Event m_hTerminateEvent;

        Microsoft::WRL::ComPtr<ID3D11Texture2D> m_StagingTexture;
        UINT m_StagingWidth = 0;
        UINT m_StagingHeight = 0;

        SharedFrameWriter m_FrameWriter;
    };

    class IndirectDeviceContext
    {
    public:
        IndirectDeviceContext(_In_ WDFDEVICE WdfDevice);
        virtual ~IndirectDeviceContext();

        void InitAdapter();
        void FinishInit();

    protected:
        WDFDEVICE m_WdfDevice;
        IDDCX_ADAPTER m_Adapter;
    };

    class IndirectMonitorContext
    {
    public:
        IndirectMonitorContext(_In_ IDDCX_MONITOR Monitor);
        virtual ~IndirectMonitorContext();

        void AssignSwapChain(IDDCX_SWAPCHAIN SwapChain, LUID RenderAdapter, HANDLE NewFrameEvent);
        void UnassignSwapChain();

    private:
        IDDCX_MONITOR m_Monitor;
        std::unique_ptr<SwapChainProcessor> m_ProcessingThread;
    };
}
