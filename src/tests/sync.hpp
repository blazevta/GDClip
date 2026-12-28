#pragma once
#include "../core/Common.hpp"
#include <cstdio>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
using namespace gdclip;

static bool inSync(std::string const& path, int wantW, int wantH, double skip = 0, int* redCorner = nullptr) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IMFSourceReader> r;
    if (FAILED(MFCreateSourceReaderFromURL(widen(path).c_str(), nullptr, &r)))
        return printf("  can't open %s\n", path.c_str()), false;
    auto use = [&](DWORD stream, GUID major, GUID sub) {
        ComPtr<IMFMediaType> t;
        MFCreateMediaType(&t);
        t->SetGUID(MF_MT_MAJOR_TYPE, major);
        t->SetGUID(MF_MT_SUBTYPE, sub);
        return SUCCEEDED(r->SetCurrentMediaType(stream, nullptr, t.Get()));
    };
    DWORD const V = MF_SOURCE_READER_FIRST_VIDEO_STREAM, A = MF_SOURCE_READER_FIRST_AUDIO_STREAM;
    if (!use(V, MFMediaType_Video, MFVideoFormat_NV12) || !use(A, MFMediaType_Audio, MFAudioFormat_Float))
        return false;
    ComPtr<IMFMediaType> t;
    r->GetCurrentMediaType(V, &t);
    UINT32 w = 0, h = 0;
    MFGetAttributeSize(t.Get(), MF_MT_FRAME_SIZE, &w, &h);
    std::vector<double> flash, beep;
    bool lit = skip > 0, loud = lit;
    double videoEnd = 0, audioEnd = 0, quietFor = 1;
    for (DWORD stream : {V, A})
        for (;;) {
            DWORD flags = 0, len = 0;
            LONGLONG ts = 0;
            ComPtr<IMFSample> s;
            if (FAILED(r->ReadSample(stream, 0, nullptr, &flags, &ts, &s)) ||
                (flags & MF_SOURCE_READERF_ENDOFSTREAM))
                break;
            if (!s)
                continue;
            ComPtr<IMFMediaBuffer> b;
            BYTE* d;
            s->ConvertToContiguousBuffer(&b);
            b->Lock(&d, nullptr, &len);
            if (stream == V) {
                size_t uv = len * 2 / 3 + (size_t)10 * w + 21;
                if (redCorner && d[uv] > 200)
                    ++*redCorner;
                bool now = d[(size_t)h / 2 * w + w / 2] > 200;
                if (now && !lit && ts > secs(skip))
                    flash.push_back(ts / 1e7);
                lit = now;
                videoEnd = ts / 1e7;
            } else
                for (DWORD i = 0; i + 8 <= len; i += 8) {
                    float v = std::abs(((float*)(d + i))[0]);
                    double at = ts / 1e7 + i / 8 / 48000.;
                    if (v > .08f) {
                        if (!loud && quietFor > .3 && at > skip)
                            beep.push_back(at);
                        loud = true;
                        quietFor = 0;
                    } else {
                        loud = false;
                        quietFor += 1 / 48000.;
                    }
                    audioEnd = at;
                }
            b->Unlock();
        }
    double worst = 0;
    size_t n = std::min(flash.size(), beep.size());
    for (size_t i = 0; i < n; ++i)
        worst = std::max(worst, std::abs(flash[i] - beep[i]));
    printf(
        "  %ux%u, %zu flashes, %zu beeps, worst offset %.0f ms, video %.2fs audio %.2fs\n", w, h,
        flash.size(), beep.size(), worst * 1000, videoEnd, audioEnd
    );
    return (int)w == wantW && (int)h == wantH && n > 0 && flash.size() == beep.size() && worst < .06 &&
           std::abs(videoEnd - audioEnd) < .1;
}
