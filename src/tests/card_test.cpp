#include "../core/Card.hpp"
#include "../core/Vertical.hpp"
#include "sync.hpp"
#include <cstdio>

static bool overlaps(Box a, Box b) {
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

int main(int, char** a) {
    ComScope com;
    MFStartup(MF_VERSION);
    std::wstring dir = widen(a[1]);
    int bad = 0;
    auto check = [&](bool ok, char const* w) {
        printf("  %s %s\n", ok ? "ok" : "!!", w);
        bad += !ok;
    };
    auto face = std::make_shared<Image>(Image{60, 60});
    for (int y = 0; y < 60; ++y)
        for (int x = 0; x < 60; ++x) {
            bool in = (x - 30) * (x - 30) + (y - 30) * (y - 30) < 800;
            face->bgra.insert(
                face->bgra.end(),
                {(uint8_t)(in * 40), (uint8_t)(in * 60), (uint8_t)(in * 230), (uint8_t)(in * 255)}
            );
        }
    CardInfo info{"Blaze Circles", "blaze", "Extreme Demon", 12345, face};
    Config c;
    for (auto [w, h, fps, name] : {std::tuple{1280, 720, 60, L"wide"}, {1080, 1920, 30, L"tall"}}) {
        VideoFormat fmt{w, h, fps, 14};
        Config cfg = h > w ? verticalConfig(c) : c;
        std::string error;
        H264Encoder enc;
        std::vector<PacketPtr> video;
        std::vector<uint8_t> px((size_t)w * h * 4), nv12(px.size() * 3 / 8);
        check(enc.open(fmt, error), "encoder");
        int const total = fps * 7;
        Ticks const base = secs(500);
        for (int i = 0; i < total; ++i) {
            for (size_t k = 0; k < px.size(); k += 4) {
                px[k] = 160;
                px[k + 1] = 90;
                px[k + 2] = (uint8_t)(40 + i % 60);
                px[k + 3] = 255;
            }
            bgraToNv12(px.data(), w, h, nv12.data());
            enc.encode(nv12.data(), base + i * (kSecond / fps), video);
        }
        enc.drain(video);
        auto before = video;
        Ticks t = now();
        bool ok = burnCard(fmt, enc.header(), video, info, cfg, dir + L"\\card.mp4", error);
        printf("%ls: %.2fs %s\n", name, (double)(now() - t) / kSecond, error.c_str());
        check(ok, "card goes on");
        check(
            GetFileAttributesW((dir + L"\\card.mp4").c_str()) == INVALID_FILE_ATTRIBUTES, "temp file removed"
        );
        bool times = video.size() == before.size();
        size_t same = 0;
        for (size_t i = 0; times && i < video.size(); ++i) {
            times = video[i]->pts == before[i]->pts;
            same += video[i] == before[i];
        }
        check(times, "no frames lost or moved");
        check(same >= (size_t)fps, "the rest of the clip isn't touched");
        std::wstring path = dir + L"\\" + name + L".mp4";
        check(writeMp4(path, fmt, enc.header(), video, {}, error), "write");

        using Microsoft::WRL::ComPtr;
        ComPtr<IMFSourceReader> r;
        ComPtr<IMFMediaType> type;
        ComPtr<IMFAttributes> attrs;
        MFCreateAttributes(&attrs, 1);
        attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
        MFCreateSourceReaderFromURL(path.c_str(), attrs.Get(), &r);
        MFCreateMediaType(&type);
        type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        r->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, type.Get());
        Box box = cardBox(cfg, makeCard(info, cfg, w, h), w, h);
        int frames = 0, wrong = 0;
        for (;;) {
            DWORD flags = 0, len = 0;
            LONGLONG ts = 0;
            ComPtr<IMFSample> s;
            if (FAILED(
                    r->ReadSample((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, &ts, &s)
                ) ||
                (flags & MF_SOURCE_READERF_ENDOFSTREAM))
                break;
            if (!s)
                continue;
            ComPtr<IMFMediaBuffer> b;
            BYTE* d;
            s->ConvertToContiguousBuffer(&b);
            b->Lock(&d, nullptr, &len);
            ComPtr<IMFMediaType> now;
            UINT32 stride = 0;
            r->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &now);
            now->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride);
            for (int y = 0; y < h; ++y)
                memmove(d + (size_t)y * w * 4, d + (size_t)y * stride, (size_t)w * 4);
            double at = ts / 1e7;
            auto* in = d + ((size_t)(box.y + 6) * w + box.x + box.w / 2) * 4;
            auto* out = d + ((size_t)h / 8 * w + w / 2) * 4;
            bool dark = in[0] < 80, clear = std::abs(in[0] - 160) < 12;
            int red = 40 + frames % 60;
            if ((at > .9 && at < 4.6 && !dark) || ((at < .28 || at > 5.4) && !clear) ||
                std::abs(out[2] - red) > 9 || std::abs(out[0] - 160) > 9)
                ++wrong;
            if (frames == fps * 2)
                savePng(dir + L"\\" + name + L".png", d, w, h);
            b->Unlock();
            ++frames;
        }
        printf("  %d of %d frames, %d wrong\n", frames, total, wrong);
        check(frames == total && !wrong, "card comes and goes, picture stays the same around it");
    }

    c.heart = (int)HeartSource::File;
    c.cam = true;
    c.camX = 0;
    c.camY = 1;
    c.heartY = .5f;
    for (auto [w, h] : {std::pair{1920, 1080}, {1080, 1920}}) {
        Config cfg = h > w ? verticalConfig(c) : c;
        Box b = cardBox(cfg, makeCard(info, cfg, w, h), w, h);
        check(
            !overlaps(b, heartBox(cfg, w, h)) && !overlaps(b, webcamBox(cfg, w, h, 16 / 9.f)),
            "stays off the webcam and heart rate"
        );
    }
    CardInfo odd{std::string(200, 'W'), "", "", 0, nullptr};
    Image wide = makeCard(odd, c, 1920, 1080), tall = makeCard(odd, c, 1080, 1920);
    check(wide.width <= 1000 && tall.width <= 1000, "long names get cut");
    printf(bad ? "FAILED %d\n" : "ALL OK\n", bad);
    return bad;
}
