#include "AppAudio.hpp"
#include "AudioCapture.hpp"
#include <audioclientactivationparams.h>
#include <mmdeviceapi.h>
#include <tlhelp32.h>
#include <wrl/implements.h>
#include <wrl/client.h>
#include <map>
#pragma comment(lib, "mmdevapi.lib")

using namespace Microsoft::WRL;

namespace gdclip {
    namespace {
        class Activation
            : public RuntimeClass<
                  RuntimeClassFlags<ClassicCom>, FtmBase, IActivateAudioInterfaceCompletionHandler> {
        public:
            HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);

            ~Activation() {
                CloseHandle(done);
            }

            STDMETHODIMP ActivateCompleted(IActivateAudioInterfaceAsyncOperation*) override {
                SetEvent(done);
                return S_OK;
            }
        };

        DWORD findProgram(std::vector<std::wstring> const& names) {
            std::map<DWORD, DWORD> parents;
            HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
            if (snap == INVALID_HANDLE_VALUE)
                return 0;
            PROCESSENTRY32W e{sizeof e};
            for (BOOL more = Process32FirstW(snap, &e); more; more = Process32NextW(snap, &e))
                for (auto const& n : names)
                    if (!_wcsicmp(e.szExeFile, n.c_str()))
                        parents[e.th32ProcessID] = e.th32ParentProcessID;
            CloseHandle(snap);
            std::map<DWORD, int> children;
            for (auto [id, parent] : parents)
                if (parents.contains(parent))
                    ++children[parent];
            DWORD best = 0;
            int most = -1;
            for (auto [id, parent] : parents)
                if (!parents.contains(parent) && children[id] > most) {
                    best = id;
                    most = children[id];
                }
            return best;
        }

        ComPtr<IAudioClient> openProcess(DWORD id) {
            AUDIOCLIENT_ACTIVATION_PARAMS params{};
            params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
            params.ProcessLoopbackParams.TargetProcessId = id;
            params.ProcessLoopbackParams.ProcessLoopbackMode =
                PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;
            PROPVARIANT blob{};
            blob.vt = VT_BLOB;
            blob.blob.cbSize = sizeof params;
            blob.blob.pBlobData = (BYTE*)&params;

            auto handler = Make<Activation>();
            ComPtr<IActivateAudioInterfaceAsyncOperation> op;
            if (FAILED(ActivateAudioInterfaceAsync(
                    VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient), &blob, handler.Get(), &op
                )))
                return nullptr;
            if (WaitForSingleObject(handler->done, 5000) != WAIT_OBJECT_0)
                return nullptr;
            HRESULT result = E_FAIL;
            ComPtr<IUnknown> unknown;
            ComPtr<IAudioClient> client;
            if (SUCCEEDED(op->GetActivateResult(&result, &unknown)) && SUCCEEDED(result))
                unknown.As(&client);
            return client;
        }
    }

    std::vector<std::wstring> const& AppAudio::discord() {
        static std::vector<std::wstring> const names{
            L"Discord.exe", L"DiscordPTB.exe", L"DiscordCanary.exe", L"Vesktop.exe"
        };
        return names;
    }

    void AppAudio::start(std::vector<std::wstring> const& programs, double seconds) {
        stop();
        m_programs = programs;
        m_ring.reset(48000, 2, seconds);
        m_quit = false;
        m_thread = std::thread([this] { run(); });
    }

    void AppAudio::stop() {
        m_quit = true;
        if (m_thread.joinable())
            m_thread.join();
        m_ok = m_found = false;
        m_level = 0;
    }

    void AppAudio::run() {
        ComScope com;
        while (!m_quit) {
            DWORD id = findProgram(m_programs);
            m_found = id != 0;
            if (id)
                session(id);
            m_ok = m_found = false;
            m_level = 0;
            for (int i = 0; i < 40 && !m_quit; ++i)
                Sleep(50);
        }
    }

    void AppAudio::session(DWORD id) {
        HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, id);
        auto client = openProcess(id);
        ComPtr<IAudioCaptureClient> cap;
        WAVEFORMATEX fmt = floatFormat(2);
        DWORD flags = AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
                      AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        HANDLE ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (client &&
            SUCCEEDED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 1'000'000, 0, &fmt, nullptr)) &&
            SUCCEEDED(client->SetEventHandle(ready)) && SUCCEEDED(client->GetService(IID_PPV_ARGS(&cap))) &&
            SUCCEEDED(client->Start())) {
            m_ok = true;
            auto running = [&] {
                return !process || WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
            };
            while (!m_quit && running()) {
                if (WaitForSingleObject(ready, 200) == WAIT_TIMEOUT)
                    m_level = 0;
                if (FAILED(readPackets(cap.Get(), m_ring, 2, m_level)))
                    break;
            }
            client->Stop();
        }
        CloseHandle(ready);
        if (process)
            CloseHandle(process);
    }
}
