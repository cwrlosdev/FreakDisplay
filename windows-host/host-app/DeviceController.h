#pragma once
// DeviceController.h
//
// Creates/destroys the FreakDisplay virtual monitor at runtime using the
// SwDevice ("software device") API, the same mechanism Microsoft's public
// IddSampleApp uses. This is what makes "Conectar" / "Desconectar" in the
// Host UI actually add/remove a real Windows monitor, instead of requiring
// a reboot or manual Device Manager fiddling:
//
//   1. The installer stages FreakDisplayIdd.inf into the Driver Store once
//      (pnputil /add-driver ... /install) -- this does NOT create a device.
//   2. At runtime, SwDeviceCreate("FreakDisplayIdd", ...) asks Windows to
//      instantiate a software-enumerated device node with hardware ID
//      "FreakDisplayIdd". Windows silently matches it against the staged
//      INF and loads FreakDisplayIdd.dll -- the monitor appears within a
//      second or two.
//   3. SwDeviceClose() removes the device node; the monitor disappears from
//      Display Settings immediately.
//
// Requires the process to be elevated (Administrator) -- see the app
// manifest in main.cpp's resource and docs/BUILD_WINDOWS.md.

#include <windows.h>
#include <swdevice.h>
#include <functional>

#pragma comment(lib, "swdevice.lib")

namespace FreakDisplay
{
    class DeviceController
    {
    public:
        using StatusCallback = std::function<void(bool success, HRESULT hr)>;

        bool Start(StatusCallback onResult)
        {
            if (m_hSwDevice) return true; // already running

            m_hEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            m_callback = std::move(onResult);

            SW_DEVICE_CREATE_INFO createInfo = {};
            createInfo.cbSize = sizeof(createInfo);
            createInfo.pszInstanceId = L"FreakDisplayIdd";
            createInfo.pszzHardwareIds = L"FreakDisplayIdd\0\0";
            createInfo.pszzCompatibleIds = L"FreakDisplayIdd\0\0";
            createInfo.pszDeviceDescription = L"FreakDisplay Virtual Monitor";
            createInfo.CapabilityFlags =
                SWDeviceCapabilitiesRemovable |
                SWDeviceCapabilitiesSilentInstall |
                SWDeviceCapabilitiesDriverRequired;

            HRESULT hr = SwDeviceCreate(
                L"FreakDisplayIdd",
                L"HTREE\\ROOT\\0",
                &createInfo,
                0, nullptr,
                &DeviceController::CreationCallback,
                this,
                &m_hSwDevice);

            if (FAILED(hr))
            {
                if (m_callback) m_callback(false, hr);
                return false;
            }

            DWORD wait = WaitForSingleObject(m_hEvent, 10000);
            bool ok = (wait == WAIT_OBJECT_0) && m_lastResult == S_OK;
            if (m_callback) m_callback(ok, m_lastResult);
            return ok;
        }

        void Stop()
        {
            if (m_hSwDevice)
            {
                SwDeviceClose(m_hSwDevice);
                m_hSwDevice = nullptr;
            }
            if (m_hEvent) { CloseHandle(m_hEvent); m_hEvent = nullptr; }
        }

        bool IsRunning() const { return m_hSwDevice != nullptr; }

        ~DeviceController() { Stop(); }

    private:
        static void WINAPI CreationCallback(HSWDEVICE, HRESULT hrCreateResult, PVOID pContext, PCWSTR)
        {
            auto* self = static_cast<DeviceController*>(pContext);
            self->m_lastResult = hrCreateResult;
            SetEvent(self->m_hEvent);
        }

        HSWDEVICE m_hSwDevice = nullptr;
        HANDLE m_hEvent = nullptr;
        HRESULT m_lastResult = S_OK;
        StatusCallback m_callback;
    };
}
