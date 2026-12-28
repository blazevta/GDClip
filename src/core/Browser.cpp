#include "Browser.hpp"
#include <array>
#include <filesystem>
#include <wincodec.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace gdclip {
    ImagePtr decodeImage(void const* data, size_t size) {
        ComPtr<IWICImagingFactory> f;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapDecoder> dec;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> conv;
        if (FAILED(
                CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))
            ))
            return nullptr;
        if (FAILED(f->CreateStream(&stream)) ||
            FAILED(stream->InitializeFromMemory((BYTE*)data, (DWORD)size)))
            return nullptr;
        if (FAILED(f->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &dec)))
            return nullptr;
        if (FAILED(dec->GetFrame(0, &frame)) || FAILED(f->CreateFormatConverter(&conv)))
            return nullptr;
        if (FAILED(conv->Initialize(
                frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                WICBitmapPaletteTypeCustom
            )))
            return nullptr;
        UINT w, h;
        conv->GetSize(&w, &h);
        auto img = std::make_shared<Image>();
        img->width = w;
        img->height = h;
        img->bgra.resize((size_t)w * h * 4);
        if (FAILED(conv->CopyPixels(nullptr, w * 4, (UINT)img->bgra.size(), img->bgra.data())))
            return nullptr;
        return img;
    }

    namespace {
        std::string_view field(std::string const& m, std::string_view key, size_t from = 0) {
            std::string k = "\"" + std::string(key) + "\":";
            size_t p = m.find(k, from);
            if (p == std::string::npos)
                return {};
            p += k.size();
            if (m[p] == '"') {
                size_t e = m.find('"', ++p);
                return e == std::string::npos ? std::string_view{} : std::string_view(m).substr(p, e - p);
            }
            size_t e = m.find_first_of(",}", p);
            return std::string_view(m).substr(p, e - p);
        }

        std::vector<uint8_t> unbase64(std::string_view s) {
            static auto const table = [] {
                std::array<int8_t, 256> t;
                t.fill(-1);
                char const* a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
                for (int i = 0; i < 64; ++i)
                    t[(uint8_t)a[i]] = (int8_t)i;
                return t;
            }();
            std::vector<uint8_t> out;
            out.reserve(s.size() * 3 / 4);
            uint32_t v = 0;
            int bits = 0;
            for (unsigned char c : s) {
                if (table[c] < 0)
                    continue;
                v = v << 6 | table[c];
                if ((bits += 6) >= 8)
                    out.push_back((uint8_t)(v >> (bits -= 8)));
            }
            return out;
        }

        std::string quote(std::string const& s) {
            std::string o = "\"";
            for (unsigned char c : s) {
                if (c == '"' || c == '\\') {
                    o += '\\';
                    o += (char)c;
                } else if (c < 32) {
                    char b[8];
                    snprintf(b, sizeof b, "\\u%04x", c);
                    o += b;
                } else
                    o += (char)c;
            }
            return o + "\"";
        }
    }

    std::string Browser::cleanUrl(std::string url) {
        while (!url.empty() && isspace((unsigned char)url.front()))
            url.erase(url.begin());
        while (!url.empty() && isspace((unsigned char)url.back()))
            url.pop_back();
        if (url.empty())
            return {};
        if (url.size() > 2 && isalpha((unsigned char)url[0]) && url[1] == ':') {
            for (auto& c : url)
                if (c == '\\')
                    c = '/';
            return "file:///" + url;
        }
        std::string low = url;
        for (auto& c : low)
            c = (char)tolower((unsigned char)c);
        if (low.starts_with("http://") || low.starts_with("https://") || low.starts_with("file:///"))
            return url;
        if (low.find("://") != std::string::npos || low.starts_with("javascript:") ||
            low.starts_with("data:") || low.starts_with("edge:"))
            return {};
        return "https://" + url;
    }

    void Browser::show(std::vector<PageSource> pages) {
        std::vector<PageSource> list;
        for (auto& p : pages) {
            p.url = cleanUrl(p.url);
            p.width = std::clamp(p.width, 32, 1920);
            p.height = std::clamp(p.height, 32, 1080);
            if (!p.url.empty() && std::find(list.begin(), list.end(), p) == list.end())
                list.push_back(p);
        }
        std::sort(list.begin(), list.end());
        if (list == m_wanted)
            return;
        stop();
        m_wanted = list;
        if (list.empty())
            return;
        m_quit = false;
        m_thread = std::thread([this, list] { run(list); });
    }

    void Browser::stop() {
        m_quit = true;
        if (HANDLE job = m_job)
            TerminateJobObject(job, 0);
        if (m_thread.joinable())
            m_thread.join();
        m_wanted.clear();
        std::lock_guard l(m_mutex);
        m_images.clear();
        m_status.clear();
    }

    ImagePtr Browser::latest(PageSource const& p) const {
        PageSource k = p;
        k.url = cleanUrl(k.url);
        k.width = std::clamp(k.width, 32, 1920);
        k.height = std::clamp(k.height, 32, 1080);
        std::lock_guard l(m_mutex);
        auto it = m_images.find(k);
        return it == m_images.end() ? nullptr : it->second;
    }

    std::vector<std::wstring> Browser::installed() {
        std::vector<std::wstring> out;
        auto add = [&](std::wstring p) {
            std::error_code ec;
            if (std::filesystem::exists(p, ec) && std::find(out.begin(), out.end(), p) == out.end())
                out.push_back(p);
        };
        for (auto name : {L"msedge.exe", L"chrome.exe", L"brave.exe", L"vivaldi.exe"})
            for (auto root : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER}) {
                WCHAR path[MAX_PATH];
                DWORD size = sizeof path;
                auto key = std::wstring(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\") + name;
                if (RegGetValueW(root, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, path, &size) ==
                    ERROR_SUCCESS) {
                    std::wstring p = path;
                    std::erase(p, L'"');
                    add(p);
                }
            }
        return out;
    }

    bool Browser::launch() {
        auto all = installed();
        if (all.empty()) {
            say("Needs Edge, Chrome or another Chromium browser");
            return false;
        }
        if (startProcess(all[m_try++ % all.size()]))
            return true;
        say("Couldn't start the browser");
        return false;
    }

    bool Browser::startProcess(std::wstring const& exe) {
        SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
        HANDLE childIn, childOut;
        if (!CreatePipe(&childIn, &m_in, &sa, 1 << 16) || !CreatePipe(&m_out, &childOut, &sa, 1 << 20))
            return false;
        SetHandleInformation(m_in, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(m_out, HANDLE_FLAG_INHERIT, 0);
        std::wstring cmd = L"\"" + exe +
                           L"\" --headless=new --remote-debugging-pipe --remote-debugging-io-pipes=" +
                           std::to_wstring((uintptr_t)childIn) + L"," + std::to_wstring((uintptr_t)childOut) +
                           L" --user-data-dir=\"" + profileDir +
                           L"\" --no-first-run --no-default-browser-check --disable-extensions --disable-sync"
                           L" --disable-background-networking --mute-audio --hide-scrollbars "
                           L"--autoplay-policy=no-user-gesture-required about:blank";

        HANDLE share[2]{childIn, childOut};
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        std::vector<uint8_t> mem(size);
        auto* attrs = (LPPROC_THREAD_ATTRIBUTE_LIST)mem.data();
        InitializeProcThreadAttributeList(attrs, 1, 0, &size);
        UpdateProcThreadAttribute(
            attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, share, sizeof share, nullptr, nullptr
        );
        STARTUPINFOEXW si{};
        si.StartupInfo.cb = sizeof si;
        si.lpAttributeList = attrs;
        PROCESS_INFORMATION pi{};
        bool ok = CreateProcessW(
            exe.c_str(), cmd.data(), nullptr, nullptr, TRUE,
            EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED | BELOW_NORMAL_PRIORITY_CLASS, nullptr, nullptr,
            &si.StartupInfo, &pi
        );
        DeleteProcThreadAttributeList(attrs);
        CloseHandle(childIn);
        CloseHandle(childOut);
        if (!ok)
            return false;
        HANDLE job = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};
        lim.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &lim, sizeof lim);
        AssignProcessToJobObject(job, pi.hProcess);
        m_job = job;
        ResumeThread(pi.hThread);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return true;
    }

    void
    Browser::send(std::string const& method, std::string const& params, std::string const& session, int id) {
        std::string m = "{\"id\":" + std::to_string(id ? id : ++m_nextId) + ",\"method\":\"" + method +
                        "\",\"params\":{" + params + "}";
        if (!session.empty())
            m += ",\"sessionId\":\"" + session + "\"";
        m += "}";
        DWORD n;
        WriteFile(m_in, m.c_str(), (DWORD)m.size() + 1, &n, nullptr);
    }

    static std::string pageSession(std::string const& msg) {
        size_t tail = msg.rfind("\"sessionId\":\"");
        return tail == std::string::npos ? "" : std::string(field(msg, "sessionId", tail));
    }

    void Browser::handle(std::string const& msg) {
        std::string const head = msg.substr(0, 200), method(field(head, "method"));
        if (method == "Page.screencastFrame")
            return onPicture(msg);
        if (method == "Page.domContentEventFired" || method == "Page.loadEventFired")
            return send("Page.startScreencast", "\"format\":\"png\",\"everyNthFrame\":3", pageSession(msg));
        if (method == "Inspector.targetCrashed")
            return say("A page crashed");
        if (head.starts_with("{\"id\":"))
            onReply(atoi(head.c_str() + 6), msg);
    }

    void Browser::onPicture(std::string const& msg) {
        std::string const session = pageSession(msg);
        size_t meta = msg.find("\"metadata\":");
        std::string number(field(msg, "sessionId", meta == std::string::npos ? 0 : meta));
        send("Page.screencastFrameAck", "\"sessionId\":" + number, session);
        auto page =
            std::find_if(m_pages.begin(), m_pages.end(), [&](Page const& p) { return p.session == session; });
        if (page == m_pages.end())
            return;
        auto png = unbase64(field(msg, "data"));
        auto img = decodeImage(png.data(), png.size());
        if (!img)
            return;
        std::lock_guard l(m_mutex);
        m_images[page->source] = img;
        m_status = "Showing";
        m_gotFrame = true;
    }

    void Browser::onReply(int id, std::string const& msg) {
        int const index = id % 100 - 1;
        if (index < 0 || index >= (int)m_pages.size())
            return;
        auto& page = m_pages[index];
        switch (id - index - 1) {
        case kCreate: {
            std::string target(field(msg, "targetId"));
            if (target.empty())
                return say("The browser refused to open a page");
            send(
                "Target.attachToTarget", "\"flatten\":true,\"targetId\":\"" + target + "\"", {},
                kAttach + index + 1
            );
            break;
        }
        case kAttach:
            page.session = field(msg, "sessionId");
            if (page.session.empty())
                return say("The browser refused to open a page");
            openPage(page, kNavigate + index + 1);
            break;
        case kNavigate:
            if (auto err = field(msg, "errorText"); !err.empty())
                say("Page didn't load: " + std::string(err));
            break;
        }
    }

    void Browser::openPage(Page const& page, int id) {
        std::string size = "\"width\":" + std::to_string(page.source.width) +
                           ",\"height\":" + std::to_string(page.source.height);
        send("Page.enable", "", page.session);
        send(
            "Emulation.setDeviceMetricsOverride", size + ",\"deviceScaleFactor\":1,\"mobile\":false",
            page.session
        );
        send(
            "Emulation.setDefaultBackgroundColorOverride", "\"color\":{\"r\":0,\"g\":0,\"b\":0,\"a\":0}",
            page.session
        );
        send("Page.navigate", "\"url\":" + quote(page.source.url), page.session, id);
    }

    void Browser::readMessages() {
        std::string pending;
        std::vector<char> buf(1 << 18);
        DWORD n;
        while (!m_quit && ReadFile(m_out, buf.data(), (DWORD)buf.size(), &n, nullptr) && n) {
            size_t from = 0;
            for (DWORD i = 0; i < n; ++i)
                if (!buf[i]) {
                    pending.append(&buf[from], i - from);
                    handle(pending);
                    pending.clear();
                    from = i + 1;
                }
            pending.append(&buf[from], n - from);
        }
    }

    void Browser::closeProcess() {
        if (HANDLE job = m_job.exchange(nullptr))
            CloseHandle(job);
        if (m_in)
            CloseHandle(m_in);
        if (m_out)
            CloseHandle(m_out);
        m_in = m_out = nullptr;
    }

    void Browser::run(std::vector<PageSource> pages) {
        ComScope com;
        std::error_code ec;
        std::filesystem::create_directories(profileDir, ec);
        while (!m_quit) {
            say("Opening page...");
            m_pages.clear();
            m_gotFrame = false;
            if (launch()) {
                for (size_t i = 0; i < pages.size(); ++i) {
                    m_pages.push_back({pages[i]});
                    send(
                        "Target.createTarget",
                        "\"url\":\"about:blank\",\"newWindow\":true,\"width\":" +
                            std::to_string(pages[i].width) + ",\"height\":" + std::to_string(pages[i].height),
                        {}, kCreate + (int)i + 1
                    );
                }
                readMessages();
            }
            if (m_gotFrame)
                --m_try;
            closeProcess();
            for (int i = 0; i < 60 && !m_quit; ++i)
                Sleep(50);
        }
    }
}
