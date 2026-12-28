#include "../core/Encoder.hpp"
#include <cstdio>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
using namespace gdclip;
using Microsoft::WRL::ComPtr;

static bool verify(std::wstring const& path, int w, int h) {
    ComPtr<IMFSourceReader> r;
    if (FAILED(MFCreateSourceReaderFromURL(path.c_str(), nullptr, &r)))
        return printf("  cannot reopen\n"), false;
    ComPtr<IMFMediaType> t;
    MFCreateMediaType(&t);
    t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    t->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
    HRESULT hr = r->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, t.Get());
    if (FAILED(hr))
        return printf("  decoder 0x%lx\n", hr), false;
    int frames = 0;
    LONGLONG last = 0;
    int y0 = -1, u0 = -1, v0 = -1;
    for (;;) {
        DWORD flags = 0;
        LONGLONG ts = 0;
        ComPtr<IMFSample> s;
        if (FAILED(r->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, &ts, &s)))
            return false;
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
            break;
        if (!s)
            continue;
        if (!frames) {
            ComPtr<IMFMediaBuffer> b;
            s->ConvertToContiguousBuffer(&b);
            BYTE* d;
            DWORD len;
            b->Lock(&d, nullptr, &len);
            int alignedH = len * 2 / 3 / w;
            y0 = d[20 * w + 20];
            u0 = d[(size_t)alignedH * w + 10 * w + 20];
            v0 = d[(size_t)alignedH * w + 10 * w + 21];
            b->Unlock();
        }
        ++frames;
        last = ts;
    }
    int audio = 0;
    for (;;) {
        DWORD flags = 0;
        ComPtr<IMFSample> s;
        if (FAILED(r->ReadSample(MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, nullptr, &flags, nullptr, &s)))
            break;
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
            break;
        if (s)
            ++audio;
    }
    printf(
        "  decoded %d frames, last %.3fs, %d audio packets, red corner YUV=%d,%d,%d (want 63,102,240)\n",
        frames, last / 1e7, audio, y0, u0, v0
    );
    return frames > 0 && audio > 0 && abs(y0 - 63) < 6 && abs(u0 - 102) < 6 && abs(v0 - 240) < 6;
}

int main(int argc, char** argv) {
    ComScope com;
    MFStartup(MF_VERSION);
    int bad = 0;

    struct {
        VideoFormat f;
        bool hw;
    } cases[] = {
        {{1920, 1080, 60, 14}, true},
        {{1280, 720, 30, 8}, true},
        {{2560, 1440, 60, 24}, true},
        {{1280, 720, 60, 8}, false}
    };

    for (auto& c : cases) {
        auto f = c.f;
        H264Encoder enc;
        std::string err;
        if (!enc.open(f, err, c.hw)) {
            printf("%dx%d open failed: %s\n", f.width, f.height, err.c_str());
            ++bad;
            continue;
        }
        std::vector<uint8_t> bgra((size_t)f.width * f.height * 4), nv(bgra.size() * 3 / 8);
        PacketRing ring;
        std::vector<PacketPtr> out;
        Ticks conv = 0, encT = 0;
        int n = f.fps * 5;
        for (int i = 0; i < n; ++i) {
            for (int y = 0; y < f.height; y += 1) {
                auto* p = (uint32_t*)&bgra[(size_t)y * f.width * 4];
                for (int x = 0; x < f.width; ++x)
                    p[x] = (x < 100 && y < 100)
                               ? 0xffff0000u
                               : (uint32_t)((x + i * 8) * 0x010203 ^ (y >> 3) * 0x050301) | 0xff000000u;
            }
            Ticks a = now();
            bgraToNv12(bgra.data(), f.width, f.height, nv.data());
            Ticks b = now();
            if (!enc.encode(nv.data(), kSecond * 100 + i * kSecond / f.fps, out)) {
                printf("encode failed at %d\n", i);
                ++bad;
                break;
            }
            Ticks d = now();
            conv += b - a;
            encT += d - b;
        }
        enc.drain(out);
        int keys = 0;
        for (auto& p : out) {
            keys += p->key;
            ring.push(p);
        }
        printf(
            "%dx%d@%d %s [%s] packets=%zu/%d keys=%d header=%zub convert=%.2fms encode=%.2fms %.1fMB\n",
            f.width, f.height, f.fps, enc.name().c_str(), enc.hardware() ? "gpu" : "cpu", out.size(), n, keys,
            enc.header().size(), conv / 1e4 / n, encT / 1e4 / n, ring.bytes() / 1e6
        );
        auto cut = ring.range(kSecond * 102 + secs(.5), kSecond * 104);
        AudioTrack t;
        t.stereo.resize(48000 * 2 * 2);
        for (size_t i = 0; i < t.stereo.size(); ++i)
            t.stereo[i] = 0.2f * sinf(i / 2 * 0.0576f);
        std::wstring path =
            widen(argv[1]) + L"\\enc_" + std::to_wstring(f.height) + (c.hw ? L"_gpu" : L"_cpu") + L".mp4";
        if (!writeMp4(path, f, enc.header(), cut, {t, t}, err)) {
            printf("  mp4 failed: %s\n", err.c_str());
            ++bad;
            continue;
        }
        if (!verify(path, f.width, f.height))
            ++bad;
    }
    printf(bad ? "FAILED %d\n" : "ALL OK\n", bad);
    return bad;
}
