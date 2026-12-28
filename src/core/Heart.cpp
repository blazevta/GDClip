#include <winsock2.h>
#include "Heart.hpp"
#include <fstream>
#include <winhttp.h>
#include <winrt/Windows.Devices.Bluetooth.Advertisement.h>
#include <winrt/Windows.Devices.Bluetooth.GenericAttributeProfile.h>
#include <winrt/Windows.Devices.Bluetooth.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.Streams.h>

namespace gdclip {
    using namespace winrt::Windows::Devices::Bluetooth;
    using namespace winrt::Windows::Devices::Bluetooth::Advertisement;
    using namespace winrt::Windows::Devices::Bluetooth::GenericAttributeProfile;

    namespace {
        class Site {
        public:
            Site(std::wstring const& host, INTERNET_PORT port, bool secure)
                : m_net(WinHttpOpen(L"GDClip", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0)),
                  m_flags(secure ? WINHTTP_FLAG_SECURE : 0) {
                WinHttpSetTimeouts(m_net, 4000, 4000, 4000, 4000);
                m_host = WinHttpConnect(m_net, host.c_str(), port, 0);
            }

            ~Site() {
                WinHttpCloseHandle(m_host);
                WinHttpCloseHandle(m_net);
            }

            Site(Site const&) = delete;
            Site& operator=(Site const&) = delete;

            DWORD get(std::wstring const& path, std::wstring const& headers, std::string& body) {
                HINTERNET req =
                    WinHttpOpenRequest(m_host, L"GET", path.c_str(), nullptr, nullptr, nullptr, m_flags);
                DWORD code = 0, size = sizeof code, got = 0;
                auto* extra = headers.empty() ? nullptr : headers.c_str();
                if (WinHttpSendRequest(req, extra, (DWORD)headers.size(), nullptr, 0, 0, 0) &&
                    WinHttpReceiveResponse(req, nullptr)) {
                    WinHttpQueryHeaders(
                        req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &code, &size,
                        nullptr
                    );
                    body.resize(8192);
                    WinHttpReadData(req, body.data(), (DWORD)body.size(), &got);
                    body.resize(got);
                }
                WinHttpCloseHandle(req);
                return code;
            }

        private:
            HINTERNET m_net, m_host = nullptr;
            DWORD m_flags;
        };
    }

    int Heart::parseMeasurement(uint8_t const* d, size_t n) {
        if (n < 2)
            return 0;
        if (d[0] & 1)
            return n >= 3 ? d[1] | (d[2] << 8) : 0;
        return d[1];
    }

    int Heart::parseText(std::string const& s) {
        for (size_t i = 0; i < s.size();) {
            if (!isdigit((unsigned char)s[i])) {
                ++i;
                continue;
            }
            int v = 0;
            size_t len = 0;
            while (i < s.size() && isdigit((unsigned char)s[i])) {
                if (len++ < 6)
                    v = v * 10 + (s[i] - '0');
                ++i;
            }
            if (v >= 25 && v <= 250)
                return v;
        }
        return 0;
    }

    int Heart::parseLink(std::string const& body) {
        std::string low = body;
        for (auto& c : low)
            c = (char)tolower((unsigned char)c);
        for (auto key : {"heart_rate", "heartrate", "heart-rate", "\"bpm\"", "\"hr\"", "\"value\""}) {
            size_t p = low.find(key);
            if (p == std::string::npos)
                continue;
            p += strlen(key);
            if (int v = parseText(low.substr(p, 24)))
                return v;
        }
        return low.find('{') == std::string::npos ? parseText(body) : 0;
    }

    int Heart::parseOsc(uint8_t const* d, size_t n) {
        auto str = [&](size_t& at) {
            std::string s;
            while (at < n && d[at])
                s += (char)d[at++];
            at = (at / 4 + 1) * 4;
            return s;
        };
        auto be32 = [&](size_t at) {
            return (uint32_t)d[at] << 24 | d[at + 1] << 16 | d[at + 2] << 8 | d[at + 3];
        };
        size_t at = 0;
        std::string address = str(at);
        if (address == "#bundle") {
            at = 16;
            while (at + 4 <= n) {
                size_t len = be32(at);
                at += 4;
                if (len > n - at)
                    return 0;
                if (int v = parseOsc(d + at, len))
                    return v;
                at += len;
            }
            return 0;
        }
        for (auto& c : address)
            c = (char)tolower((unsigned char)c);
        auto leaf = address.substr(address.rfind('/') + 1);
        bool named = leaf == "hr" || leaf == "bpm" || leaf.find("heartrate") != std::string::npos ||
                     leaf.find("heart_rate") != std::string::npos;
        std::string types = str(at);
        if (!named || types.size() < 2 || at + 4 > n)
            return 0;
        uint32_t raw = be32(at);
        float f;
        memcpy(&f, &raw, 4);
        int v = types[1] == 'i' ? (int)raw : types[1] == 'f' && f > 0 && f < 1000 ? (int)std::lround(f) : 0;
        return v >= 25 && v <= 250 ? v : 0;
    }

    void Heart::start(Options o) {
        stop();
        m_opt = std::move(o);
        if (m_opt.source == HeartSource::Off)
            return;
        m_quit = false;
        m_thread = std::thread([this] { run(); });
    }

    void Heart::stop() {
        m_quit = true;
        if (m_thread.joinable())
            m_thread.join();
        std::lock_guard l(m_mutex);
        m_samples.clear();
        m_found.clear();
        m_status.clear();
    }

    bool Heart::wait(int ms) {
        for (int i = 0; i < ms && !m_quit; i += 25)
            Sleep(25);
        return !m_quit;
    }

    void Heart::push(int bpm) {
        if (bpm < 25 || bpm > 250)
            return;
        std::lock_guard l(m_mutex);
        m_samples.push_back({now(), bpm});
        while (m_samples.size() > 4000)
            m_samples.pop_front();
        m_status = "Connected";
    }

    int Heart::bpm() const {
        std::lock_guard l(m_mutex);
        if (m_samples.empty() || now() - m_samples.back().at > secs(10))
            return 0;
        return m_samples.back().bpm;
    }

    std::vector<Heart::Sample> Heart::history(Ticks from, Ticks to) const {
        std::lock_guard l(m_mutex);
        std::vector<Sample> out;
        for (auto const& s : m_samples)
            if (s.at >= from && s.at <= to)
                out.push_back(s);
        return out;
    }

    void Heart::run() {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        while (!m_quit) {
            try {
                if (m_opt.source == HeartSource::Bluetooth)
                    bluetooth();
                else if (m_opt.source == HeartSource::Pulsoid)
                    pulsoid();
                else if (m_opt.source == HeartSource::Link)
                    link();
                else if (m_opt.source == HeartSource::Osc)
                    osc();
                else
                    file();
            } catch (winrt::hresult_error const&) {
                say("Lost the heart rate monitor, retrying");
            } catch (std::exception const&) {
                say("Lost the heart rate monitor, retrying");
            }
            wait(2000);
        }
        winrt::uninit_apartment();
    }

    uint64_t Heart::findMonitor() {
        std::atomic<uint64_t> address{0};
        BluetoothLEAdvertisementWatcher watcher;
        watcher.ScanningMode(BluetoothLEScanningMode::Active);
        watcher.AdvertisementFilter().Advertisement().ServiceUuids().Append(GattServiceUuids::HeartRate());
        auto token = watcher.Received([&](auto const&, BluetoothLEAdvertisementReceivedEventArgs const& e) {
            uint64_t a = e.BluetoothAddress();
            std::string id = std::to_string(a), name = winrt::to_string(e.Advertisement().LocalName());
            {
                std::lock_guard l(m_mutex);
                auto it =
                    std::find_if(m_found.begin(), m_found.end(), [&](Device const& d) { return d.id == id; });
                if (it == m_found.end())
                    m_found.push_back({id, name.empty() ? "Heart rate monitor" : name});
                else if (!name.empty())
                    it->name = name;
            }
            if (m_opt.device.empty() || m_opt.device == id)
                address = a;
        });
        watcher.Start();
        while (!address && wait(100)) {}
        watcher.Stop();
        watcher.Received(token);
        return address;
    }

    void Heart::bluetooth() {
        if (!BluetoothAdapter::GetDefaultAsync().get())
            return say("This PC has no Bluetooth");
        say("Looking for a heart rate monitor...");
        uint64_t const address = findMonitor();
        if (m_quit)
            return;
        say("Connecting...");
        auto device = BluetoothLEDevice::FromBluetoothAddressAsync(address).get();
        if (!device)
            return say("Could not connect, retrying");
        auto services =
            device.GetGattServicesForUuidAsync(GattServiceUuids::HeartRate(), BluetoothCacheMode::Uncached)
                .get();
        if (services.Status() != GattCommunicationStatus::Success || !services.Services().Size()) {
            device.Close();
            return say("Could not connect, retrying");
        }
        auto service = services.Services().GetAt(0);
        auto chars = service
                         .GetCharacteristicsForUuidAsync(
                             GattCharacteristicUuids::HeartRateMeasurement(), BluetoothCacheMode::Uncached
                         )
                         .get();
        if (chars.Status() == GattCommunicationStatus::Success && chars.Characteristics().Size()) {
            auto ch = chars.Characteristics().GetAt(0);
            auto changed = ch.ValueChanged([this](auto const&, GattValueChangedEventArgs const& e) {
                auto buf = e.CharacteristicValue();
                push(parseMeasurement(buf.data(), buf.Length()));
            });
            auto st = ch.WriteClientCharacteristicConfigurationDescriptorAsync(
                            GattClientCharacteristicConfigurationDescriptorValue::Notify
            )
                          .get();
            if (st == GattCommunicationStatus::Success)
                while (device.ConnectionStatus() == BluetoothConnectionStatus::Connected && wait(500)) {}
            ch.ValueChanged(changed);
        }
        service.Close();
        device.Close();
        if (!m_quit)
            say("Lost the heart rate monitor, retrying");
    }

    void Heart::pulsoid() {
        if (m_opt.token.empty())
            return say("Paste your Pulsoid token first");

        Site site(L"dev.pulsoid.net", INTERNET_DEFAULT_HTTPS_PORT, true);
        std::wstring auth = L"Authorization: Bearer " + widen(m_opt.token);
        do {
            std::string body;
            DWORD code = site.get(
                L"/api/v1/data/heart_rate/latest?response_mode=text_plain_only_heart_rate", auth, body
            );
            if (!code)
                say("Can't reach Pulsoid");
            else if (code == 200)
                push(parseText(body));
            else if (code == 412)
                say("Pulsoid has no heart rate yet, is your monitor on?");
            else if (code == 401 || code == 403)
                say("Pulsoid didn't accept that token");
            else
                say("Pulsoid error " + std::to_string(code));
        } while (wait(1000));
    }

    void Heart::file() {
        if (m_opt.file.empty())
            return say("Choose the text file your heart rate app writes");
        do {
            std::ifstream f(widen(m_opt.file).c_str());
            char buf[256]{};
            f.read(buf, sizeof buf - 1);
            int v = parseText(buf);
            if (v)
                push(v);
            else
                say(f.gcount() ? "No heart rate in that file yet" : "Can't read that file");
        } while (wait(500));
    }

    void Heart::link() {
        std::wstring url = widen(m_opt.link);
        if (url.empty())
            return say("Paste a link first");
        if (url.find(L"://") == std::wstring::npos)
            url = L"https://" + url;
        URL_COMPONENTS u{sizeof u};
        WCHAR host[256]{}, path[2048]{};
        u.lpszHostName = host;
        u.dwHostNameLength = 255;
        u.lpszUrlPath = path;
        u.dwUrlPathLength = 2047;
        if (!WinHttpCrackUrl(url.c_str(), 0, 0, &u))
            return say("That link doesn't look right");

        Site site(host, u.nPort, u.nScheme == INTERNET_SCHEME_HTTPS);
        do {
            std::string body;
            if (!site.get(path[0] ? path : L"/", {}, body))
                say("Can't reach that link");
            else if (int v = parseLink(body))
                push(v);
            else
                say("No heart rate on that page. Widgets go in Overlays as a web page instead.");
        } while (wait(1000));
    }

    void Heart::osc() {
        WSADATA wsa;
        if (WSAStartup(MAKEWORD(2, 2), &wsa))
            return;
        SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons((u_short)m_opt.port);
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        DWORD timeout = 200;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (char const*)&timeout, sizeof timeout);
        if (bind(s, (sockaddr*)&a, sizeof a) == SOCKET_ERROR) {
            say("Another app is using port " + std::to_string(m_opt.port));
        } else {
            say("Waiting for an app to send your heart rate to port " + std::to_string(m_opt.port));
            uint8_t buf[4096];
            while (!m_quit) {
                int n = recv(s, (char*)buf, sizeof buf, 0);
                if (n > 0)
                    if (int v = parseOsc(buf, n))
                        push(v);
            }
        }
        closesocket(s);
        WSACleanup();
    }
}
