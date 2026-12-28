#include "Webcam.hpp"
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace gdclip {
    static std::string text(IMFActivate* a, GUID const& key) {
        WCHAR* s = nullptr;
        UINT32 n = 0;
        if (FAILED(a->GetAllocatedString(key, &s, &n)))
            return {};
        std::string out = narrow(s);
        CoTaskMemFree(s);
        return out;
    }

    template <class F>
    static void eachCamera(F&& f) {
        ComPtr<IMFAttributes> attrs;
        MFCreateAttributes(&attrs, 1);
        attrs->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
        IMFActivate** list = nullptr;
        UINT32 n = 0;
        if (FAILED(MFEnumDeviceSources(attrs.Get(), &list, &n)))
            return;
        for (UINT32 i = 0; i < n; ++i) {
            f(list[i]);
            list[i]->Release();
        }
        CoTaskMemFree(list);
    }

    std::vector<Device> Webcam::list() {
        ComScope com;
        MFStartup(MF_VERSION);
        std::vector<Device> out;
        eachCamera([&](IMFActivate* a) {
            out.push_back(
                {text(a, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK),
                 text(a, MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME)}
            );
        });
        MFShutdown();
        return out;
    }

    void Webcam::start(std::string const& id, int height, int fps) {
        stop();
        m_id = id;
        m_height = height;
        m_fps = fps;
        m_quit = false;
        say("Starting...");
        m_thread = std::thread([this] { run(); });
    }

    void Webcam::stop() {
        m_quit = true;
        if (m_thread.joinable())
            m_thread.join();
        std::lock_guard l(m_mutex);
        m_latest.reset();
        m_status.clear();
    }

    void Webcam::run() {
        ComScope com;
        MFStartup(MF_VERSION);
        while (!m_quit) {
            session();
            {
                std::lock_guard l(m_mutex);
                m_latest.reset();
            }
            for (int i = 0; i < 40 && !m_quit; ++i)
                Sleep(50);
        }
        MFShutdown();
    }

    static constexpr DWORD kStream = (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM;

    static ComPtr<IMFMediaType> closestMode(IMFSourceReader* reader, int height, int wantFps) {
        ComPtr<IMFMediaType> best;
        double bestCost = 1e18;
        for (DWORD i = 0;; ++i) {
            ComPtr<IMFMediaType> t;
            if (FAILED(reader->GetNativeMediaType(kStream, i, &t)))
                return best;
            UINT32 w = 0, h = 0, num = 0, den = 1;
            MFGetAttributeSize(t.Get(), MF_MT_FRAME_SIZE, &w, &h);
            MFGetAttributeRatio(t.Get(), MF_MT_FRAME_RATE, &num, &den);
            double fps = den ? (double)num / den : 0;
            double cost = std::abs((double)h - height) * 10;
            cost += fps < wantFps - 1 ? (wantFps - fps) * 60 : (fps - wantFps) * 2;
            if (cost < bestCost) {
                bestCost = cost;
                best = t;
            }
        }
    }

    static std::shared_ptr<Image> copyPicture(IMFSample* sample, UINT32 w, UINT32 h, LONG stride) {
        ComPtr<IMFMediaBuffer> buffer;
        sample->ConvertToContiguousBuffer(&buffer);
        BYTE* pixels;
        DWORD len;
        if (!buffer || FAILED(buffer->Lock(&pixels, nullptr, &len)))
            return nullptr;
        std::shared_ptr<Image> img;
        size_t row = (size_t)w * 4, step = (size_t)std::abs(stride);
        if (len >= step * (h - 1) + row) {
            img = std::make_shared<Image>();
            img->width = w;
            img->height = h;
            img->bgra.resize(row * h);
            for (UINT32 y = 0; y < h; ++y)
                memcpy(&img->bgra[y * row], pixels + step * (stride < 0 ? h - 1 - y : y), row);
        }
        buffer->Unlock();
        return img;
    }

    void Webcam::session() {
        ComPtr<IMFActivate> pick;
        eachCamera([&](IMFActivate* a) {
            bool match =
                !m_id.empty() && text(a, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK) == m_id;
            if (match || !pick)
                pick = a;
        });
        if (!pick)
            return say("No webcam found");
        ComPtr<IMFMediaSource> source;
        if (FAILED(pick->ActivateObject(IID_PPV_ARGS(&source))))
            return say("Another app is using the webcam");
        ComPtr<IMFAttributes> attrs;
        MFCreateAttributes(&attrs, 2);
        attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
        ComPtr<IMFSourceReader> reader;
        if (FAILED(MFCreateSourceReaderFromMediaSource(source.Get(), attrs.Get(), &reader))) {
            source->Shutdown();
            return say("Could not open the webcam");
        }

        if (auto best = closestMode(reader.Get(), m_height, m_fps))
            reader->SetCurrentMediaType(kStream, nullptr, best.Get());
        ComPtr<IMFMediaType> rgb;
        MFCreateMediaType(&rgb);
        rgb->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        rgb->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        HRESULT hr = reader->SetCurrentMediaType(kStream, nullptr, rgb.Get());
        ComPtr<IMFMediaType> cur;
        if (SUCCEEDED(hr))
            hr = reader->GetCurrentMediaType(kStream, &cur);
        if (FAILED(hr)) {
            source->Shutdown();
            return say("This webcam's video format isn't supported");
        }
        UINT32 w = 0, h = 0, strideRaw = 0, num = 0, den = 1;
        MFGetAttributeSize(cur.Get(), MF_MT_FRAME_SIZE, &w, &h);
        MFGetAttributeRatio(cur.Get(), MF_MT_FRAME_RATE, &num, &den);
        LONG stride =
            SUCCEEDED(cur->GetUINT32(MF_MT_DEFAULT_STRIDE, &strideRaw)) ? (LONG)strideRaw : (LONG)w * 4;
        char msg[64];
        snprintf(msg, sizeof msg, "%ux%u at %.0f fps", w, h, den ? (double)num / den : 0.0);
        say(msg);

        while (!m_quit) {
            DWORD flags = 0;
            ComPtr<IMFSample> s;
            hr = reader->ReadSample(kStream, 0, nullptr, &flags, nullptr, &s);
            if (FAILED(hr) || (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM))) {
                say("Webcam disconnected");
                break;
            }
            if (!s)
                continue;
            if (auto img = copyPicture(s.Get(), w, h, stride)) {
                std::lock_guard l(m_mutex);
                m_latest = std::move(img);
            }
        }
        source->Shutdown();
    }
}
