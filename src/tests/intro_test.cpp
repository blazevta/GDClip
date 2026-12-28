#include "../core/Intro.hpp"
#include <cstdio>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
using namespace gdclip;
using Microsoft::WRL::ComPtr;

void withGdi(void (*fn)(void*), void* arg);

int main(int, char** a) {
    ComScope com;
    MFStartup(MF_VERSION);
    int bad = 0;
    withGdi(
        [](void* dir) {
            std::vector<uint8_t> tall(1080 * 1920 * 4);
            drawIntro(tall.data(), 1080, 1920, 1.1);
            savePng(widen((char*)dir) + L"\\intro_tall.png", tall.data(), 1080, 1920);
        },
        a[1]
    );

    struct {
        VideoFormat f;
        bool hw;
    } cases[] = {
        {{1920, 1080, 60, 14}, true},
        {{1080, 1920, 30, 9}, true},
        {{2560, 1440, 144, 30}, true},
        {{1280, 720, 30, 8}, false}
    };

    for (auto& c : cases) {
        auto f = c.f;
        H264Encoder enc;
        std::string err;
        if (!enc.open(f, err, c.hw)) {
            printf("open failed: %s\n", err.c_str());
            ++bad;
            continue;
        }
        std::vector<uint8_t> px((size_t)f.width * f.height * 4), nv(px.size() * 3 / 8);
        for (size_t i = 0; i < px.size(); i += 4) {
            px[i] = 40;
            px[i + 1] = 200;
            px[i + 2] = 40;
            px[i + 3] = 255;
        }
        bgraToNv12(px.data(), f.width, f.height, nv.data());
        std::vector<PacketPtr> clip;
        for (int i = 0; i < f.fps * 2; ++i)
            enc.encode(nv.data(), kSecond * 50 + i * (kSecond / f.fps), clip);
        enc.drain(clip);
        Ticks t0 = now();
        auto intro = makeIntro(f, enc.header(), err);
        double took = (now() - t0) / 1e7;
        if (intro.empty()) {
            printf("%dx%d: no intro, %s\n", f.width, f.height, err.c_str());
            ++bad;
            continue;
        }
        size_t n = intro.size(), all = n + clip.size();
        std::vector<PacketPtr> v;
        for (auto& p : intro) {
            auto q = std::make_shared<Packet>(*p);
            q->pts += clip[0]->pts - (Ticks)n * (kSecond / f.fps);
            v.push_back(q);
        }
        v.insert(v.end(), clip.begin(), clip.end());
        AudioTrack t;
        t.stereo.resize(all * 48000 / f.fps * 2);
        std::wstring path = widen(a[1]) + L"\\intro_" + std::to_wstring(f.height) + L".mp4";
        if (!writeMp4(path, f, enc.header(), v, {t}, err)) {
            printf("mp4: %s\n", err.c_str());
            ++bad;
            continue;
        }

        ComPtr<IMFSourceReader> r;
        ComPtr<IMFMediaType> mt;
        MFCreateMediaType(&mt);
        MFCreateSourceReaderFromURL(path.c_str(), nullptr, &r);
        mt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        mt->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        r->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, mt.Get());
        size_t frames = 0, wrong = 0;
        for (;;) {
            DWORD flags = 0;
            LONGLONG ts = 0;
            ComPtr<IMFSample> s;
            if (FAILED(r->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, &ts, &s))) {
                ++wrong;
                break;
            }
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
                break;
            if (!s)
                continue;
            ComPtr<IMFMediaBuffer> b;
            s->ConvertToContiguousBuffer(&b);
            BYTE* d;
            DWORD len;
            b->Lock(&d, nullptr, &len);
            bool green = d[20 * f.width + 20] > 100;
            b->Unlock();
            if (green != (frames >= n))
                ++wrong;
            ++frames;
        }
        printf(
            "%dx%d@%d %s: intro %zu frames in %.2fs, decoded %zu of %zu, wrong %zu\n", f.width, f.height,
            f.fps, enc.name().c_str(), n, took, frames, all, wrong
        );
        if (frames != all || wrong)
            ++bad;
    }
    std::vector<uint8_t> px(960 * 540 * 4), sheet(960 * 3 * 540 * 2 * 4);
    double at[] = {.08, .24, .45, .56, 1.1, 1.68};

    struct Ctx {
        std::vector<uint8_t>*px, *sheet;
        double* at;
    } ctx{&px, &sheet, at};

    withGdi(
        [](void* v) {
            auto& c = *(Ctx*)v;
            for (int i = 0; i < 6; ++i) {
                drawIntro(c.px->data(), 960, 540, c.at[i]);
                for (int y = 0; y < 540; ++y)
                    memcpy(
                        c.sheet->data() + ((size_t)(i / 3 * 540 + y) * 2880 + i % 3 * 960) * 4,
                        c.px->data() + y * 960 * 4, 960 * 4
                    );
            }
        },
        &ctx
    );
    for (size_t i = 3; i < sheet.size(); i += 4)
        sheet[i] = 255;
    savePng(widen(a[1]) + L"\\intro.png", sheet.data(), 2880, 1080);
    printf(bad ? "FAILED %d\n" : "ALL OK\n", bad);
    return bad;
}

#include <objidl.h>

namespace Gdiplus {
    using std::max;
    using std::min;
}

#include <gdiplus.h>

void withGdi(void (*fn)(void*), void* arg) {
    ULONG_PTR t;
    Gdiplus::GdiplusStartupInput in;
    Gdiplus::GdiplusStartup(&t, &in, nullptr);
    fn(arg);
    Gdiplus::GdiplusShutdown(t);
}
