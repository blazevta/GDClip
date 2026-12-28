#include "Mic.hpp"
#include "AudioCapture.hpp"
#include <avrt.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>
#pragma comment(lib, "avrt.lib")

using Microsoft::WRL::ComPtr;

namespace gdclip {
    std::vector<Device> Mic::list() {
        std::vector<Device> out;
        ComScope com;
        ComPtr<IMMDeviceEnumerator> en;
        ComPtr<IMMDeviceCollection> all;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))))
            return out;
        if (FAILED(en->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &all)))
            return out;
        UINT n = 0;
        all->GetCount(&n);
        for (UINT i = 0; i < n; ++i) {
            ComPtr<IMMDevice> dev;
            ComPtr<IPropertyStore> props;
            LPWSTR id = nullptr;
            if (FAILED(all->Item(i, &dev)) || FAILED(dev->GetId(&id)))
                continue;
            Device d{narrow(id), "Microphone"};
            CoTaskMemFree(id);
            PROPVARIANT name;
            PropVariantInit(&name);
            if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props)) &&
                SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &name)) && name.vt == VT_LPWSTR)
                d.name = narrow(name.pwszVal);
            PropVariantClear(&name);
            out.push_back(std::move(d));
        }
        return out;
    }

    void Mic::start(std::string const& id, double seconds) {
        stop();
        m_id = id;
        m_ring.reset(48000, 1, seconds);
        m_quit = false;
        m_thread = std::thread([this] { run(); });
    }

    void Mic::stop() {
        m_quit = true;
        if (m_thread.joinable())
            m_thread.join();
        m_ok = false;
        m_level = 0;
    }

    void Mic::run() {
        ComScope com;
        while (!m_quit) {
            session();
            m_ok = false;
            m_level = 0;
            for (int i = 0; i < 20 && !m_quit; ++i)
                Sleep(50);
        }
    }

    bool Mic::session() {
        ComPtr<IMMDeviceEnumerator> en;
        ComPtr<IMMDevice> dev;
        ComPtr<IAudioClient> client;
        ComPtr<IAudioCaptureClient> cap;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))))
            return false;
        if (!m_id.empty())
            en->GetDevice(widen(m_id).c_str(), &dev);
        if (!dev && FAILED(en->GetDefaultAudioEndpoint(eCapture, eConsole, &dev)))
            return false;
        if (FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client)))
            return false;

        WAVEFORMATEX fmt = floatFormat(1);
        DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                      AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 1'000'000, 0, &fmt, nullptr)))
            return false;
        HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        client->SetEventHandle(ev);
        bool started = SUCCEEDED(client->GetService(IID_PPV_ARGS(&cap))) && SUCCEEDED(client->Start());
        DWORD task = 0;
        HANDLE mm = AvSetMmThreadCharacteristicsW(L"Audio", &task);
        m_ok = started;
        while (started && !m_quit) {
            WaitForSingleObject(ev, 200);
            if (FAILED(readPackets(cap.Get(), m_ring, 1, m_level)))
                break;
        }
        client->Stop();
        if (mm)
            AvRevertMmThreadCharacteristics(mm);
        CloseHandle(ev);
        return started;
    }
}
