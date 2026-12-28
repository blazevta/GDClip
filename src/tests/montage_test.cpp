#include "../core/Encoder.hpp"
#include "../core/Montage.hpp"
#include "sync.hpp"
#include <cstdio>
#include <filesystem>
#include <fstream>
namespace fs = std::filesystem;

static bool makeClip(std::wstring const& path, VideoFormat f, double seconds, uint32_t color) {
    H264Encoder enc;
    std::string err;
    if (!enc.open(f, err))
        return false;
    std::vector<uint8_t> px((size_t)f.width * f.height * 4), nv(px.size() * 3 / 8);
    std::vector<PacketPtr> video;
    auto on = [&](double t) {
        double left = seconds - t;
        return left - std::floor(left) < .4;
    };
    int n = (int)(seconds * f.fps);
    for (int i = 0; i < n; ++i) {
        auto* p = (uint32_t*)px.data();
        std::fill(p, p + (size_t)f.width * f.height, color);
        for (int y = 0; y < f.height / 6; ++y)
            std::fill(p + y * f.width, p + y * f.width + f.width / 6, 0xffff0000u);
        if (on((double)i / f.fps))
            for (int y = f.height * 2 / 5; y < f.height * 3 / 5; ++y)
                std::fill(p + y * f.width + f.width * 2 / 5, p + y * f.width + f.width * 3 / 5, 0xffffffffu);
        bgraToNv12(px.data(), f.width, f.height, nv.data());
        enc.encode(nv.data(), i * (kSecond / f.fps), video);
    }
    enc.drain(video);
    std::vector<AudioTrack> tracks(2);
    tracks[0].name = "Everything";
    tracks[1].name = "Mic";
    tracks[0].stereo.resize((size_t)(seconds * 48000) * 2);
    tracks[1].stereo.resize(tracks[0].stereo.size());
    for (size_t i = 0; i < tracks[0].stereo.size() / 2; ++i)
        tracks[0].stereo[i * 2] = tracks[0].stereo[i * 2 + 1] =
            on(i / 48000.) ? .3f * (float)sin(i * .0576) : 0.f;
    return writeMp4(path, f, enc.header(), video, tracks, err);
}

int main(int, char** a) {
    ComScope com;
    MFStartup(MF_VERSION);
    int bad = 0;
    auto check = [&](bool ok, char const* w) {
        printf("  %s %s\n", ok ? "ok" : "!!", w);
        bad += !ok;
    };
    auto n = parseClipName("A - B - 43% new best - 2026-12-27 16.25.10");
    check(
        n.level == "A - B" && n.what == "43% new best" && n.percent == 43 && n.when == "2026-12-27 16.25.10",
        "clip name"
    );
    check(
        !parseClipName("random video").percent && !parseClipName("X - 40-100% run - 2026").percent,
        "other names"
    );

    std::wstring dir = widen(a[1]) + L"\\clips";
    fs::remove_all(dir);
    fs::create_directories(dir);
    auto file = [&](char const* name) {
        return dir + L"\\" + widen(name) + L".mp4";
    };
    makeClip(file("Bloodbath - 43% new best - 2026-01-02 10.00.00"), {1280, 720, 30, 8}, 12, 0xff203060);
    makeClip(file("Bloodbath - Complete - 2026-01-04 10.00.00"), {1920, 1080, 60, 14}, 4, 0xff206030);
    makeClip(file("Bloodbath - 71% new best - 2026-01-03 10.00.00"), {1920, 1080, 60, 14}, 3, 0xff602030);
    std::ofstream(file("Bloodbath - 71% new best - 2026-01-03 11.00.00").c_str()) << "x";
    std::ofstream(file("Bloodbath - 50% - 2026-01-03 11.00.00").c_str()) << "x";
    std::ofstream(file("Other - 12% new best - 2026-01-03 11.00.00").c_str()) << "x";
    auto found = progressClips(dir);
    check(found.size() == 1 && found.contains("Bloodbath"), "only levels with 2 or more");
    auto& list = found["Bloodbath"];
    check(
        list.size() == 3 && list[0].percent == 43 && list[1].percent == 71 && list[2].percent == 100,
        "in order"
    );

    std::atomic<float> progress{0};
    std::string error;
    std::wstring out = widen(a[1]) + L"\\progress.mp4";
    Ticks t0 = now();
    bool ok = makeMontage(list, out, 14, progress, error);
    printf("  took %.1fs for 17s of video, %s\n", (now() - t0) / 1e7, error.c_str());
    check(ok && progress == 1, "made the video");
    int upright = 0;
    check(inSync(narrow(out), 1920, 1080, 0, &upright), "sound and picture line up all the way");
    printf("  %d frames the right way up\n", upright);
    check(upright > 700, "not upside down");

    list.push_back({dir + L"\\missing.mp4", "99%", "", 99});
    std::vector<MontageClip> broken{list[3]};
    check(!makeMontage(broken, out + L"2", 14, progress, error) && !fs::exists(out + L"2"), "missing clips");
    std::vector<MontageClip> tall;
    for (int n = 1; n <= 2; ++n) {
        VideoFormat fmt{1080, 1920, 30, 9};
        H264Encoder enc;
        std::string why;
        std::vector<PacketPtr> video;
        std::vector<uint8_t> nv12((size_t)1080 * 1920 * 3 / 2, 128);
        for (int y = 0; y < 1920; ++y)
            for (int x = 0; x < 1080; ++x)
                nv12[(size_t)y * 1080 + x] = x < 540 ? 40 : 200;
        enc.open(fmt, why);
        for (int i = 0; i < 30; ++i)
            enc.encode(nv12.data(), i * (kSecond / 30), video);
        enc.drain(video);
        std::wstring path = widen(a[1]) + L"\\tall" + std::to_wstring(n) + L".mp4";
        writeMp4(path, fmt, enc.header(), video, {{"Everything", std::vector<float>(96000)}}, why);
        tall.push_back({path, std::to_string(n * 10) + "%", "", n * 10});
    }
    std::wstring joined = widen(a[1]) + L"\\tall.mp4";
    std::atomic<float> at{0};
    std::string why;
    check(makeMontage(tall, joined, 9, at, why), "joins vertical clips");
    {
        using Microsoft::WRL::ComPtr;
        DWORD const V = (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM;
        ComPtr<IMFSourceReader> r;
        ComPtr<IMFMediaType> t, native;
        MFCreateSourceReaderFromURL(joined.c_str(), nullptr, &r);
        MFCreateMediaType(&t);
        t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        t->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        r->SetCurrentMediaType(V, nullptr, t.Get());
        r->GetNativeMediaType(V, 0, &native);
        UINT32 w = 0, h = 0, stride = 0;
        MFGetAttributeSize(native.Get(), MF_MT_FRAME_SIZE, &w, &h);
        int frames = 0, wrong = 0;
        for (;;) {
            DWORD flags = 0, len = 0;
            LONGLONG ts = 0;
            ComPtr<IMFSample> s;
            if (FAILED(r->ReadSample(V, 0, nullptr, &flags, &ts, &s)) ||
                (flags & MF_SOURCE_READERF_ENDOFSTREAM))
                break;
            if (!s)
                continue;
            ComPtr<IMFMediaType> now;
            r->GetCurrentMediaType(V, &now);
            now->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride);
            ComPtr<IMFMediaBuffer> b;
            BYTE* d;
            s->ConvertToContiguousBuffer(&b);
            b->Lock(&d, nullptr, &len);
            for (int y = 600; y < 1920; y += 40)
                if (std::abs(d[(size_t)y * stride + 500] - 40) > 12 ||
                    std::abs(d[(size_t)y * stride + 580] - 200) > 12) {
                    ++wrong;
                    break;
                }
            b->Unlock();
            ++frames;
        }
        printf("  vertical: %ux%u, %d frames, %d skewed\n", w, h, frames, wrong);
        check(w == 1080 && h == 1920 && frames > 50 && !wrong, "vertical picture is straight");
    }
    printf(bad ? "FAILED %d\n" : "ALL OK\n", bad);
    return bad;
}
