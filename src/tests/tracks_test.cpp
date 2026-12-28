#include "../core/AppAudio.hpp"
#include "../core/Encoder.hpp"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
using namespace gdclip;
using Microsoft::WRL::ComPtr;

static float tone(std::vector<float> const& mono, double hz) {
    double re = 0, im = 0;
    for (size_t i = 0; i < mono.size(); ++i) {
        re += mono[i] * cos(6.283185307 * hz * i / 48000);
        im += mono[i] * sin(6.283185307 * hz * i / 48000);
    }
    return (float)(2 * std::sqrt(re * re + im * im) / std::max<size_t>(mono.size(), 1));
}

static std::vector<std::vector<float>> readTracks(std::wstring const& path) {
    std::map<DWORD, std::vector<float>> byId;
    for (DWORD i = 0;; ++i) {
        ComPtr<IMFSourceReader> r;
        if (FAILED(MFCreateSourceReaderFromURL(path.c_str(), nullptr, &r)))
            break;
        r->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
        ComPtr<IMFMediaType> native, t;
        if (FAILED(r->GetNativeMediaType(i, 0, &native)))
            break;
        GUID major;
        native->GetMajorType(&major);
        if (major != MFMediaType_Audio)
            continue;
        MFCreateMediaType(&t);
        t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        t->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
        r->SetStreamSelection(i, TRUE);
        if (FAILED(r->SetCurrentMediaType(i, nullptr, t.Get())))
            continue;
        ComPtr<IMFMediaSource> source;
        ComPtr<IMFPresentationDescriptor> pd;
        ComPtr<IMFStreamDescriptor> sd;
        BOOL on;
        DWORD track = 0;
        r->GetServiceForStream((DWORD)MF_SOURCE_READER_MEDIASOURCE, GUID_NULL, IID_PPV_ARGS(&source));
        source->CreatePresentationDescriptor(&pd);
        pd->GetStreamDescriptorByIndex(i, &on, &sd);
        sd->GetStreamIdentifier(&track);
        auto& mono = byId[track];
        for (;;) {
            DWORD flags = 0;
            ComPtr<IMFSample> s;
            if (FAILED(r->ReadSample(i, 0, nullptr, &flags, nullptr, &s)) ||
                (flags & MF_SOURCE_READERF_ENDOFSTREAM))
                break;
            if (!s)
                continue;
            ComPtr<IMFMediaBuffer> b;
            s->ConvertToContiguousBuffer(&b);
            BYTE* d;
            DWORD len;
            b->Lock(&d, nullptr, &len);
            for (DWORD k = 0; k + 8 <= len; k += 8)
                mono.push_back(((float*)(d + k))[0]);
            b->Unlock();
        }
    }
    std::vector<std::vector<float>> out;
    for (auto& [id, mono] : byId)
        out.push_back(std::move(mono));
    return out;
}

static void playTone(double hz, float volume, double seconds) {
    ComPtr<IMMDeviceEnumerator> en;
    ComPtr<IMMDevice> dev;
    ComPtr<IAudioClient> client;
    ComPtr<IAudioRenderClient> render;
    CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en));
    if (!en || FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)))
        return;
    dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client);
    WAVEFORMATEX f{WAVE_FORMAT_IEEE_FLOAT, 2, 48000, 384000, 8, 32, 0};
    client->Initialize(
        AUDCLNT_SHAREMODE_SHARED,
        AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, 1'000'000, 0, &f,
        nullptr
    );
    client->GetService(IID_PPV_ARGS(&render));
    UINT32 size = 0;
    client->GetBufferSize(&size);
    client->Start();
    Ticks end = now() + secs(seconds);
    for (int64_t at = 0; now() < end; Sleep(10)) {
        UINT32 used = 0;
        client->GetCurrentPadding(&used);
        BYTE* d;
        UINT32 n = size - used;
        if (!n || FAILED(render->GetBuffer(n, &d)))
            continue;
        for (UINT32 i = 0; i < n; ++i, ++at)
            ((float*)d)[i * 2] = ((float*)d)[i * 2 + 1] = volume * (float)sin(6.283185307 * hz * at / 48000);
        render->ReleaseBuffer(n, 0);
    }
    client->Stop();
}

static PROCESS_INFORMATION spawn(std::wstring exe, std::wstring const& args) {
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    std::wstring cmd = L"\"" + exe + L"\" " + args;
    CreateProcessW(
        exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi
    );
    return pi;
}

int wmain(int argc, wchar_t** a) {
    ComScope com;
    if (argc > 3 && !wcscmp(a[1], L"play")) {
        playTone(_wtof(a[2]), .004f, _wtof(a[3]));
        return 0;
    }
    if (argc > 3 && !wcscmp(a[1], L"parent")) {
        auto p = spawn(a[0], std::wstring(L"play ") + a[2] + L" " + a[3]);
        WaitForSingleObject(p.hProcess, 20000);
        return 0;
    }
    MFStartup(MF_VERSION);
    int bad = 0;
    auto check = [&](bool ok, char const* w) {
        printf("  %s %s\n", ok ? "ok" : "!!", w);
        bad += !ok;
    };

    VideoFormat f{640, 360, 30, 2};
    H264Encoder enc;
    std::string err;
    enc.open(f, err);
    std::vector<uint8_t> px(640 * 360 * 4, 90), nv(px.size() * 3 / 8);
    bgraToNv12(px.data(), 640, 360, nv.data());
    std::vector<PacketPtr> video;
    for (int i = 0; i < 90; ++i)
        enc.encode(nv.data(), i * (kSecond / 30), video);
    enc.drain(video);
    double const hz[] = {440, 1000, 2500};
    std::vector<AudioTrack> tracks(4);
    char const* names[] = {"Everything", "Game", "Mic", "Discord"};
    for (int k = 0; k < 4; ++k) {
        tracks[k].name = names[k];
        tracks[k].stereo.resize(48000 * 3 * 2);
        for (size_t i = 0; i < tracks[k].stereo.size(); ++i)
            for (int j = 0; j < 3; ++j)
                if (!k || k == j + 1)
                    tracks[k].stereo[i] += .2f * (float)sin(6.283185307 * hz[j] * (i / 2) / 48000);
    }
    std::wstring path = std::wstring(a[1]) + L"\\tracks.mp4";
    check(writeMp4(path, f, enc.header(), video, tracks, err), "write 4 tracks");
    std::ifstream file(path.c_str(), std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(file)), {});
    size_t last = 0;
    bool named = true;
    for (auto n : names) {
        size_t p = bytes.find(std::string("soun") + std::string(12, 0) + n + std::string(1, 0), last);
        named = named && p != std::string::npos;
        last = named ? p : last;
    }
    check(named, "tracks have their names, in order");
    auto got = readTracks(path);
    check(got.size() == 4, "4 tracks in the file");
    for (size_t k = 0; k < got.size(); ++k) {
        float v[3];
        bool ok = got[k].size() > 48000 * 2.8;
        for (int j = 0; j < 3; ++j) {
            v[j] = tone(got[k], hz[j]);
            bool want = !k || (int)k == j + 1;
            ok = ok && (want ? v[j] > .17f && v[j] < .23f : v[j] < .002f);
        }
        printf(
            "  track %zu: %.2fs  game %.4f  mic %.4f  discord %.4f\n", k + 1, got[k].size() / 48000., v[0],
            v[1], v[2]
        );
        check(ok, names[k]);
    }

    namespace fs = std::filesystem;
    std::wstring self = fs::absolute(a[0]).wstring();
    if (!self.ends_with(L".exe"))
        self += L".exe";
    std::wstring fake = std::wstring(a[1]) + L"\\gdclip-fakecord.exe";
    fs::copy_file(self, fake, fs::copy_options::overwrite_existing);
    auto friendApp = spawn(fake, L"parent 700 7");
    auto otherApp = spawn(self, L"play 1300 7");
    AppAudio app;
    app.start({L"gdclip-fakecord.exe"}, 20);
    Sleep(4000);
    Ticks at = now();
    auto raw = app.ring().read(at - secs(2.2), 48000 * 2);
    std::vector<float> mono;
    for (size_t i = 0; i < raw.size(); i += 2)
        mono.push_back(raw[i]);
    float mine = tone(mono, 700), other = tone(mono, 1300);
    printf(
        "  found=%d ok=%d level=%.4f  its sound %.5f  other program %.5f\n", app.found(), app.ok(),
        app.level(), mine, other
    );
    check(app.ok() && mine > .002f, "hears the program");
    check(other < mine / 50, "hears nothing else");
    Sleep(4500);
    check(!app.found(), "notices when the program closes");
    app.stop();
    WaitForSingleObject(friendApp.hProcess, 3000);
    WaitForSingleObject(otherApp.hProcess, 3000);
    AppAudio none;
    none.start({L"gdclip-not-running.exe"}, 5);
    Sleep(300);
    check(!none.found() && !none.ok(), "fine when it isn't open");
    none.stop();
    printf(bad ? "FAILED %d\n" : "ALL OK\n", bad);
    return bad;
}
