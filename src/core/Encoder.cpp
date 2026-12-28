#include "Encoder.hpp"
#include <strmif.h>
#include <codecapi.h>
#include <emmintrin.h>
#include <fstream>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mftransform.h>
#include <tmmintrin.h>
#include <wincodec.h>
#include <wmcodecdsp.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace gdclip {
    namespace {
        std::string hrText(char const* what, HRESULT hr) {
            char buf[160];
            snprintf(buf, sizeof buf, "%s (0x%08lX)", what, (unsigned long)hr);
            return buf;
        }

        ComPtr<IMFMediaType> videoType(GUID subtype, VideoFormat const& f) {
            ComPtr<IMFMediaType> t;
            MFCreateMediaType(&t);
            t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            t->SetGUID(MF_MT_SUBTYPE, subtype);
            t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            MFSetAttributeSize(t.Get(), MF_MT_FRAME_SIZE, f.width, f.height);
            MFSetAttributeRatio(t.Get(), MF_MT_FRAME_RATE, f.fps, 1);
            MFSetAttributeRatio(t.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
            t->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
            t->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
            t->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
            t->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
            return t;
        }

        bool scanNals(std::vector<uint8_t> const& d, std::vector<uint8_t>* header) {
            bool idr = false;
            auto startAt = [&](size_t i) {
                return i + 3 < d.size() && !d[i] && !d[i + 1] && d[i + 2] == 1;
            };
            size_t i = 0;
            while (i + 3 < d.size()) {
                if (!startAt(i)) {
                    ++i;
                    continue;
                }
                size_t nal = i + 3, end = nal;
                while (end < d.size() && !startAt(end))
                    ++end;
                if (end + 3 >= d.size())
                    end = d.size();
                int type = d[nal] & 31;
                if (type == 5)
                    idr = true;
                if (header && (type == 7 || type == 8)) {
                    size_t stop = end;
                    while (stop > nal && d[stop - 1] == 0)
                        --stop;
                    header->insert(header->end(), {0, 0, 0, 1});
                    header->insert(header->end(), d.begin() + nal, d.begin() + stop);
                }
                i = end;
            }
            return idr;
        }
    }

    struct H264Encoder::Impl {
        VideoFormat fmt;
        ComPtr<IMFTransform> mft;
        ComPtr<IMFMediaEventGenerator> events;
        ComPtr<IMFActivate> activate;
        std::vector<uint8_t> header;
        std::string name;
        bool async = false, hw = false, started = false;
        int needInput = 0;
        bool drained = false;
        MFT_OUTPUT_STREAM_INFO outInfo{};

        bool setup(std::string& error) {
            ComPtr<IMFAttributes> attrs;
            if (SUCCEEDED(mft->GetAttributes(&attrs)) && attrs) {
                UINT32 isAsync = 0;
                attrs->GetUINT32(MF_TRANSFORM_ASYNC, &isAsync);
                async = isAsync != 0;
                if (async)
                    attrs->SetUINT32(MF_TRANSFORM_ASYNC_UNLOCK, TRUE);
                attrs->SetUINT32(MF_LOW_LATENCY, TRUE);
            }
            ComPtr<ICodecAPI> codec;
            auto set32 = [&](GUID const& key, ULONG value) {
                if (!codec)
                    return;
                VARIANT v;
                VariantInit(&v);
                v.vt = VT_UI4;
                v.ulVal = value;
                codec->SetValue(&key, &v);
            };
            mft.As(&codec);
            set32(CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_PeakConstrainedVBR);
            set32(CODECAPI_AVEncCommonMeanBitRate, fmt.mbps * 1'000'000);
            set32(CODECAPI_AVEncCommonMaxBitRate, fmt.mbps * 1'500'000);
            set32(CODECAPI_AVEncMPVGOPSize, fmt.fps);
            set32(CODECAPI_AVEncMPVDefaultBPictureCount, 0);

            auto out = videoType(MFVideoFormat_H264, fmt);
            out->SetUINT32(MF_MT_AVG_BITRATE, fmt.mbps * 1'000'000);
            out->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
            HRESULT hr = mft->SetOutputType(0, out.Get(), 0);
            if (FAILED(hr)) {
                error = hrText("encoder refused this resolution/fps", hr);
                return false;
            }
            auto in = videoType(MFVideoFormat_NV12, fmt);
            in->SetUINT32(MF_MT_DEFAULT_STRIDE, fmt.width);
            hr = mft->SetInputType(0, in.Get(), 0);
            if (FAILED(hr)) {
                error = hrText("encoder refused NV12 input", hr);
                return false;
            }
            set32(CODECAPI_AVEncMPVGOPSize, fmt.fps);
            set32(CODECAPI_AVEncMPVDefaultBPictureCount, 0);

            mft->GetOutputStreamInfo(0, &outInfo);
            if (async) {
                hr = mft.As(&events);
                if (FAILED(hr)) {
                    error = hrText("encoder has no event queue", hr);
                    return false;
                }
            }
            hr = mft->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
            if (SUCCEEDED(hr))
                hr = mft->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
            if (FAILED(hr)) {
                error = hrText("encoder would not start", hr);
                return false;
            }
            started = true;
            return true;
        }

        HRESULT pull(std::vector<PacketPtr>& out) {
            MFT_OUTPUT_DATA_BUFFER buf{};
            ComPtr<IMFSample> own;
            if (!(outInfo.dwFlags &
                  (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES))) {
                ComPtr<IMFMediaBuffer> mb;
                MFCreateSample(&own);
                MFCreateMemoryBuffer(std::max<DWORD>(outInfo.cbSize, fmt.width * fmt.height), &mb);
                own->AddBuffer(mb.Get());
                buf.pSample = own.Get();
            }
            DWORD status = 0;
            HRESULT hr = mft->ProcessOutput(0, 1, &buf, &status);
            if (buf.pEvents)
                buf.pEvents->Release();
            if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
                ComPtr<IMFMediaType> t;
                if (SUCCEEDED(mft->GetOutputAvailableType(0, 0, &t)))
                    mft->SetOutputType(0, t.Get(), 0);
                if (buf.pSample && !own)
                    buf.pSample->Release();
                return S_OK;
            }
            if (FAILED(hr))
                return hr;
            ComPtr<IMFSample> sample;
            if (own)
                sample = own;
            else
                sample.Attach(buf.pSample);

            auto p = std::make_shared<Packet>();
            LONGLONG t = 0;
            sample->GetSampleTime(&t);
            p->pts = t;
            ComPtr<IMFMediaBuffer> mb;
            sample->ConvertToContiguousBuffer(&mb);
            BYTE* data;
            DWORD len;
            if (mb && SUCCEEDED(mb->Lock(&data, nullptr, &len))) {
                p->data.assign(data, data + len);
                mb->Unlock();
            }
            p->key = scanNals(p->data, header.empty() ? &header : nullptr);
            if (!p->data.empty())
                out.push_back(std::move(p));
            return S_OK;
        }

        bool pump(std::vector<PacketPtr>& out, bool block) {
            for (;;) {
                ComPtr<IMFMediaEvent> ev;
                HRESULT hr = events->GetEvent(block ? 0 : MF_EVENT_FLAG_NO_WAIT, &ev);
                if (hr == MF_E_NO_EVENTS_AVAILABLE)
                    return true;
                if (FAILED(hr))
                    return false;
                block = false;
                MediaEventType type = MEUnknown;
                ev->GetType(&type);
                if (type == METransformNeedInput)
                    ++needInput;
                else if (type == METransformHaveOutput) {
                    if (FAILED(pull(out)))
                        return false;
                } else if (type == METransformDrainComplete) {
                    drained = true;
                    return true;
                } else if (type == MEError)
                    return false;
            }
        }
    };

    H264Encoder::H264Encoder() : m(std::make_unique<Impl>()) {}

    H264Encoder::~H264Encoder() {
        close();
    }

    std::vector<uint8_t> const& H264Encoder::header() const {
        return m->header;
    }

    std::string const& H264Encoder::name() const {
        return m->name;
    }

    bool H264Encoder::hardware() const {
        return m->hw;
    }

    void H264Encoder::close() {
        if (m->mft && m->started) {
            m->mft->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
            m->mft->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0);
        }
        ComPtr<IMFShutdown> shutdown;
        if (m->mft && SUCCEEDED(m->mft.As(&shutdown)))
            shutdown->Shutdown();
        m->events.Reset();
        m->mft.Reset();
        if (m->activate)
            m->activate->ShutdownObject();
        m = std::make_unique<Impl>();
    }

    bool H264Encoder::open(VideoFormat const& fmt, std::string& error, bool allowHardware) {
        close();
        error = "no H.264 encoder found";
        for (int pass = allowHardware ? 0 : 1; pass < 2; ++pass) {
            MFT_REGISTER_TYPE_INFO in{MFMediaType_Video, MFVideoFormat_NV12};
            MFT_REGISTER_TYPE_INFO out{MFMediaType_Video, MFVideoFormat_H264};
            UINT32 flags = pass == 0 ? (MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER)
                                     : (MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_SORTANDFILTER);
            IMFActivate** list = nullptr;
            UINT32 count = 0;
            if (FAILED(MFTEnumEx(MFT_CATEGORY_VIDEO_ENCODER, flags, &in, &out, &list, &count)))
                continue;
            bool ok = false;
            for (UINT32 i = 0; i < count && !ok; ++i) {
                m = std::make_unique<Impl>();
                m->fmt = fmt;
                m->hw = pass == 0;
                m->activate = list[i];
                WCHAR* friendly = nullptr;
                UINT32 len = 0;
                if (SUCCEEDED(list[i]->GetAllocatedString(MFT_FRIENDLY_NAME_Attribute, &friendly, &len))) {
                    m->name = narrow(friendly);
                    CoTaskMemFree(friendly);
                }
                HRESULT hr = list[i]->ActivateObject(IID_PPV_ARGS(&m->mft));
                if (FAILED(hr)) {
                    error = hrText("could not start encoder", hr);
                    continue;
                }
                ok = m->setup(error);
                if (!ok)
                    close();
            }
            for (UINT32 i = 0; i < count; ++i)
                list[i]->Release();
            CoTaskMemFree(list);
            if (ok) {
                error.clear();
                return true;
            }
        }
        return false;
    }

    bool H264Encoder::encode(uint8_t const* nv12, Ticks pts, std::vector<PacketPtr>& out) {
        if (!m->mft)
            return false;
        DWORD size = m->fmt.width * m->fmt.height * 3 / 2;
        ComPtr<IMFMediaBuffer> mb;
        ComPtr<IMFSample> sample;
        if (FAILED(MFCreateMemoryBuffer(size, &mb)) || FAILED(MFCreateSample(&sample)))
            return false;
        BYTE* dst;
        if (FAILED(mb->Lock(&dst, nullptr, nullptr)))
            return false;
        memcpy(dst, nv12, size);
        mb->Unlock();
        mb->SetCurrentLength(size);
        sample->AddBuffer(mb.Get());
        sample->SetSampleTime(pts);
        sample->SetSampleDuration(kSecond / m->fmt.fps);

        if (m->async) {
            if (!m->pump(out, false))
                return false;
            while (m->needInput == 0)
                if (!m->pump(out, true))
                    return false;
            --m->needInput;
            if (FAILED(m->mft->ProcessInput(0, sample.Get(), 0)))
                return false;
            return m->pump(out, false);
        }
        HRESULT hr = m->mft->ProcessInput(0, sample.Get(), 0);
        if (hr == MF_E_NOTACCEPTING) {
            while (SUCCEEDED(m->pull(out))) {}
            hr = m->mft->ProcessInput(0, sample.Get(), 0);
        }
        if (FAILED(hr))
            return false;
        while (SUCCEEDED(m->pull(out))) {}
        return true;
    }

    void H264Encoder::drain(std::vector<PacketPtr>& out) {
        if (!m->mft)
            return;
        m->mft->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0);
        if (m->async) {
            while (!m->drained)
                if (!m->pump(out, true))
                    break;
        } else {
            while (SUCCEEDED(m->pull(out))) {}
        }
    }

    static void nameTracks(std::wstring const& path, std::vector<std::string> const& names) {
        std::fstream f(path.c_str(), std::ios::binary | std::ios::in | std::ios::out);
        auto number = [&](int bytes) {
            uint64_t v = 0;
            while (bytes--)
                v = v << 8 | (uint8_t)f.get();
            return v;
        };
        uint64_t at = 0, size = 0;
        std::string type(4, 0);
        for (;; at += size) {
            f.seekg(at);
            size = number(4);
            f.read(type.data(), 4);
            if (size == 1)
                size = number(8);
            if (!f || size < 8)
                return;
            if (type == "moov")
                break;
        }
        std::string moov(size, 0);
        f.seekg(at);
        if (!f.read(moov.data(), size))
            return;
        std::string const old = "SoundHandler";
        size_t p = 0;
        for (auto name : names) {
            p = moov.find(old, p);
            if (p == std::string::npos)
                return;
            name.resize(old.size());
            f.seekp(at + p);
            f.write(name.data(), name.size());
            p += old.size();
        }
    }

    static ComPtr<IMFMediaType> stereo(GUID const& format, UINT32 bytesPerSecond) {
        ComPtr<IMFMediaType> t;
        MFCreateMediaType(&t);
        t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        t->SetGUID(MF_MT_SUBTYPE, format);
        t->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        t->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, 48000);
        t->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
        t->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, bytesPerSecond);
        return t;
    }

    struct Mp4Writer::Impl {
        std::wstring path;
        ComPtr<IMFSinkWriter> writer;
        DWORD videoStream = 0;
        std::vector<DWORD> audioStreams;
        std::vector<std::string> names;
        HRESULT hr = S_OK;
        bool done = false;

        HRESULT write(DWORD stream, void const* data, size_t size, Ticks at, Ticks duration, bool key) {
            ComPtr<IMFMediaBuffer> mb;
            ComPtr<IMFSample> s;
            BYTE* raw;
            if (FAILED(hr = MFCreateMemoryBuffer((DWORD)size, &mb)) ||
                FAILED(hr = mb->Lock(&raw, nullptr, nullptr)))
                return hr;
            memcpy(raw, data, size);
            mb->Unlock();
            mb->SetCurrentLength((DWORD)size);
            MFCreateSample(&s);
            s->AddBuffer(mb.Get());
            s->SetSampleTime(at);
            s->SetSampleDuration(duration);
            if (key)
                s->SetUINT32(MFSampleExtension_CleanPoint, TRUE);
            return hr = writer->WriteSample(stream, s.Get());
        }
    };

    Mp4Writer::Mp4Writer() : m(std::make_unique<Impl>()) {}

    Mp4Writer::~Mp4Writer() {
        if (m->writer && !m->done) {
            m->writer.Reset();
            DeleteFileW(m->path.c_str());
        }
    }

    bool Mp4Writer::open(
        std::wstring const& path, VideoFormat const& fmt, std::vector<uint8_t> const& header,
        std::vector<std::string> const& tracks, std::string& error
    ) {
        m->path = path;
        ComPtr<IMFAttributes> attrs;
        MFCreateAttributes(&attrs, 2);
        attrs->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
        attrs->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);
        HRESULT hr = MFCreateSinkWriterFromURL(path.c_str(), nullptr, attrs.Get(), &m->writer);
        if (FAILED(hr)) {
            error = hrText("could not create the file", hr);
            return false;
        }

        m->names = tracks;
        m->audioStreams.resize(tracks.size());
        for (size_t i = tracks.size(); i-- > 0;) {
            auto& stream = m->audioStreams[i];
            auto aac = stereo(MFAudioFormat_AAC, 24000), pcm = stereo(MFAudioFormat_PCM, 192000);
            pcm->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
            if (SUCCEEDED(hr))
                hr = m->writer->AddStream(aac.Get(), &stream);
            if (SUCCEEDED(hr))
                hr = m->writer->SetInputMediaType(stream, pcm.Get(), nullptr);
        }
        if (FAILED(hr)) {
            error = hrText("could not add audio", hr);
            return false;
        }

        auto vt = videoType(MFVideoFormat_H264, fmt);
        vt->SetUINT32(MF_MT_AVG_BITRATE, fmt.mbps * 1'000'000);
        vt->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
        vt->SetBlob(MF_MT_MPEG_SEQUENCE_HEADER, header.data(), (UINT32)header.size());
        hr = m->writer->AddStream(vt.Get(), &m->videoStream);
        if (SUCCEEDED(hr))
            hr = m->writer->SetInputMediaType(m->videoStream, vt.Get(), nullptr);
        if (SUCCEEDED(hr))
            hr = m->writer->BeginWriting();
        if (FAILED(hr)) {
            error = hrText("could not add video", hr);
            return false;
        }
        return true;
    }

    bool Mp4Writer::video(Packet const& p, Ticks at, Ticks duration) {
        return SUCCEEDED(m->hr) &&
               SUCCEEDED(m->write(m->videoStream, p.data.data(), p.data.size(), at, duration, p.key));
    }

    bool Mp4Writer::audio(int track, float const* stereo, size_t frames, Ticks at) {
        if (FAILED(m->hr))
            return false;
        std::vector<int16_t> pcm(frames * 2);
        for (size_t i = 0; i < pcm.size(); ++i)
            pcm[i] = (int16_t)(std::clamp(stereo[i], -1.f, 1.f) * 32767.f);
        return SUCCEEDED(
            m->write(m->audioStreams[track], pcm.data(), pcm.size() * 2, at, frames * kSecond / 48000, false)
        );
    }

    bool Mp4Writer::finish(std::string& error) {
        if (SUCCEEDED(m->hr))
            m->hr = m->writer->Finalize();
        if (FAILED(m->hr)) {
            error = hrText("could not write the clip", m->hr);
            return false;
        }
        m->done = true;
        m->writer.Reset();
        nameTracks(m->path, m->names);
        return true;
    }

    bool writeMp4(
        std::wstring const& path, VideoFormat const& fmt, std::vector<uint8_t> const& header,
        std::vector<PacketPtr> const& video, std::vector<AudioTrack> const& audio, std::string& error
    ) {
        if (video.empty()) {
            error = "nothing was recorded yet";
            return false;
        }
        Mp4Writer out;
        std::vector<std::string> names;
        for (auto const& a : audio)
            names.push_back(a.name);
        if (!out.open(path, fmt, header, names, error))
            return false;

        Ticks base = video.front()->pts;
        Ticks frame = kSecond / fmt.fps;
        size_t audioAt = 0, audioFrames = 0;
        for (auto const& a : audio)
            audioFrames = std::max(audioFrames, a.stereo.size() / 2);

        std::vector<float> block;
        auto writeAudio = [&](Ticks until) {
            constexpr size_t kBlock = 1024;
            while (audioAt < audioFrames && (Ticks)(audioAt * kSecond / 48000) <= until) {
                size_t n = std::min(kBlock, audioFrames - audioAt);
                for (size_t i = 0; i < audio.size(); ++i) {
                    auto const& s = audio[i].stereo;
                    block.assign(n * 2, 0.f);
                    if (audioAt * 2 < s.size())
                        std::copy_n(
                            s.begin() + audioAt * 2, std::min(n * 2, s.size() - audioAt * 2), block.begin()
                        );
                    out.audio((int)i, block.data(), n, audioAt * kSecond / 48000);
                }
                audioAt += n;
            }
        };

        for (size_t i = 0; i < video.size(); ++i) {
            auto const& p = *video[i];
            if (!out.video(p, p.pts - base, i + 1 < video.size() ? video[i + 1]->pts - p.pts : frame))
                break;
            writeAudio(p.pts - base);
        }
        writeAudio(video.back()->pts - base + frame);
        return out.finish(error);
    }

    static void writeLuma(uint8_t const* bgra, int w, int h, uint8_t* yp) {
        const __m128i yc = _mm_set1_epi32((0 << 24) | (23 << 16) | (79 << 8) | 8);
        const __m128i yoff = _mm_set1_epi16((16 << 7) + 64);
        for (int y = 0; y < h; ++y) {
            uint8_t const* src = bgra + (size_t)y * w * 4;
            uint8_t* dst = yp + (size_t)y * w;
            int x = 0;
            for (; x + 16 <= w; x += 16) {
                __m128i a = _mm_maddubs_epi16(_mm_loadu_si128((__m128i const*)(src + x * 4)), yc);
                __m128i b = _mm_maddubs_epi16(_mm_loadu_si128((__m128i const*)(src + x * 4 + 16)), yc);
                __m128i c = _mm_maddubs_epi16(_mm_loadu_si128((__m128i const*)(src + x * 4 + 32)), yc);
                __m128i d = _mm_maddubs_epi16(_mm_loadu_si128((__m128i const*)(src + x * 4 + 48)), yc);
                __m128i lo = _mm_srli_epi16(_mm_add_epi16(_mm_hadd_epi16(a, b), yoff), 7);
                __m128i hi = _mm_srli_epi16(_mm_add_epi16(_mm_hadd_epi16(c, d), yoff), 7);
                _mm_storeu_si128((__m128i*)(dst + x), _mm_packus_epi16(lo, hi));
            }
            for (; x < w; ++x) {
                uint8_t const* p = src + x * 4;
                dst[x] = (uint8_t)((8 * p[0] + 79 * p[1] + 23 * p[2] + (16 << 7) + 64) >> 7);
            }
        }
    }

    static void writeChroma(uint8_t const* bgra, int w, int h, uint8_t* uvp) {
        const __m128i uc =
            _mm_set1_epi32((int)((0u << 24) | ((uint8_t)-13 << 16) | ((uint8_t)-43 << 8) | 56));
        const __m128i vc = _mm_set1_epi32((int)((0u << 24) | (56 << 16) | ((uint8_t)-51 << 8) | (uint8_t)-5));
        const __m128i coff = _mm_set1_epi16((128 << 6) + 32);
        for (int y = 0; y + 1 < h; y += 2) {
            uint8_t const* s0 = bgra + (size_t)y * w * 4;
            uint8_t const* s1 = s0 + (size_t)w * 4;
            uint8_t* dst = uvp + (size_t)(y / 2) * w;
            int x = 0;
            for (; x + 8 <= w; x += 8) {
                auto avg = [&](int off) {
                    __m128i r0 = _mm_loadu_si128((__m128i const*)(s0 + off));
                    __m128i r1 = _mm_loadu_si128((__m128i const*)(s1 + off));
                    return _mm_avg_epu8(r0, r1);
                };
                __m128i p = avg(x * 4), q = avg(x * 4 + 16);
                __m128 pf = _mm_castsi128_ps(p), qf = _mm_castsi128_ps(q);
                __m128i even = _mm_castps_si128(_mm_shuffle_ps(pf, qf, _MM_SHUFFLE(2, 0, 2, 0)));
                __m128i odd = _mm_castps_si128(_mm_shuffle_ps(pf, qf, _MM_SHUFFLE(3, 1, 3, 1)));
                __m128i m = _mm_avg_epu8(even, odd);
                __m128i u = _mm_maddubs_epi16(m, uc), v = _mm_maddubs_epi16(m, vc);
                __m128i uv = _mm_hadd_epi16(u, v);
                uv = _mm_srai_epi16(_mm_add_epi16(_mm_srai_epi16(uv, 1), coff), 6);
                uv = _mm_packus_epi16(uv, uv);
                _mm_storel_epi64((__m128i*)(dst + x), _mm_unpacklo_epi8(uv, _mm_srli_si128(uv, 4)));
            }
            for (; x + 1 < w; x += 2) {
                int c[3];
                for (int k = 0; k < 3; ++k)
                    c[k] = (s0[x * 4 + k] + s0[x * 4 + 4 + k] + s1[x * 4 + k] + s1[x * 4 + 4 + k] + 2) >> 2;
                dst[x] =
                    (uint8_t)std::clamp((56 * c[0] - 43 * c[1] - 13 * c[2] + (128 << 7) + 64) >> 7, 0, 255);
                dst[x + 1] =
                    (uint8_t)std::clamp((-5 * c[0] - 51 * c[1] + 56 * c[2] + (128 << 7) + 64) >> 7, 0, 255);
            }
        }
    }

    void bgraToNv12(uint8_t const* bgra, int w, int h, uint8_t* nv12) {
        writeLuma(bgra, w, h, nv12);
        writeChroma(bgra, w, h, nv12 + (size_t)w * h);
    }

    bool savePng(std::wstring const& path, uint8_t const* bgra, int w, int h) {
        ComPtr<IWICImagingFactory> factory;
        if (FAILED(CoCreateInstance(
                CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)
            )))
            return false;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapEncoder> enc;
        ComPtr<IWICBitmapFrameEncode> frame;
        factory->CreateStream(&stream);
        if (FAILED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)))
            return false;
        factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc);
        enc->Initialize(stream.Get(), WICBitmapEncoderNoCache);
        enc->CreateNewFrame(&frame, nullptr);
        frame->Initialize(nullptr);
        frame->SetSize(w, h);
        GUID fmt = GUID_WICPixelFormat24bppBGR;
        frame->SetPixelFormat(&fmt);
        std::vector<uint8_t> rgb((size_t)w * h * 3);
        for (size_t i = 0; i < (size_t)w * h; ++i)
            memcpy(&rgb[i * 3], &bgra[i * 4], 3);
        if (FAILED(frame->WritePixels(h, w * 3, (UINT)rgb.size(), rgb.data())))
            return false;
        return SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit());
    }
}
