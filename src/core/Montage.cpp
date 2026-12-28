#include "Montage.hpp"
#include "Encoder.hpp"
#include "Overlay.hpp"
#include "Vertical.hpp"
#include <filesystem>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

namespace gdclip {
    namespace {
        constexpr double kDeathSeconds = 10, kLabelSeconds = 2.5;
        constexpr DWORD kVideo = (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM;
        constexpr DWORD kAudio = (DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM;

        class Clip {
        public:
            int width = 0, height = 0, fps = 60;
            Ticks length = 0;

            bool open(std::wstring const& path) {
                ComPtr<IMFAttributes> attrs;
                MFCreateAttributes(&attrs, 1);
                attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
                if (FAILED(MFCreateSourceReaderFromURL(path.c_str(), attrs.Get(), &m_reader)))
                    return false;
                m_reader->SetStreamSelection((DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
                m_reader->SetStreamSelection(kVideo, TRUE);
                m_reader->SetStreamSelection(kAudio, TRUE);
                ComPtr<IMFMediaType> video, audio, got;
                MFCreateMediaType(&video);
                video->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
                video->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
                if (FAILED(m_reader->SetCurrentMediaType(kVideo, nullptr, video.Get())))
                    return false;
                MFCreateMediaType(&audio);
                audio->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
                audio->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
                audio->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
                audio->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, 48000);
                m_sound = SUCCEEDED(m_reader->SetCurrentMediaType(kAudio, nullptr, audio.Get()));
                if (FAILED(m_reader->GetNativeMediaType(kVideo, 0, &got)))
                    return false;
                UINT32 w = 0, h = 0, num = 0, den = 0;
                MFGetAttributeSize(got.Get(), MF_MT_FRAME_SIZE, &w, &h);
                MFGetAttributeRatio(got.Get(), MF_MT_FRAME_RATE, &num, &den);
                width = (int)w;
                height = (int)h;
                if (num && den)
                    fps = std::clamp((int)std::lround((double)num / den), 10, 240);
                PROPVARIANT v;
                PropVariantInit(&v);
                if (SUCCEEDED(m_reader->GetPresentationAttribute(
                        (DWORD)MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &v
                    )))
                    length = (Ticks)v.uhVal.QuadPart;
                PropVariantClear(&v);
                return width > 0 && height > 0 && length > 0;
            }

            void seek(Ticks at) {
                PROPVARIANT v;
                InitPropVariantFromInt64(at, &v);
                m_reader->SetCurrentPosition(GUID_NULL, v);
                PropVariantClear(&v);
            }

            bool frame(std::vector<uint8_t>& bgra, Ticks& at) {
                auto s = read(kVideo, at);
                if (!s)
                    return false;
                ComPtr<IMFMediaType> t;
                UINT32 stride = 0;
                m_reader->GetCurrentMediaType(kVideo, &t);
                if (t)
                    t->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride);
                bool const flipped = (int32_t)stride < 0;
                size_t const row = (size_t)width * 4, step = std::max<size_t>(std::abs((int32_t)stride), row);
                ComPtr<IMFMediaBuffer> b;
                BYTE* d;
                DWORD len = 0;
                s->ConvertToContiguousBuffer(&b);
                if (FAILED(b->Lock(&d, nullptr, &len)))
                    return false;
                size_t const rows = len / step;
                bgra.resize(row * height);
                for (size_t y = 0; y < std::min<size_t>(height, rows); ++y)
                    memcpy(&bgra[y * row], d + (flipped ? rows - 1 - y : y) * step, row);
                b->Unlock();
                return true;
            }

            bool sound(std::vector<float>& stereo, Ticks& at) {
                auto s = m_sound ? read(kAudio, at) : nullptr;
                if (!s)
                    return false;
                ComPtr<IMFMediaBuffer> b;
                BYTE* d;
                DWORD len = 0;
                s->ConvertToContiguousBuffer(&b);
                if (FAILED(b->Lock(&d, nullptr, &len)))
                    return false;
                stereo.assign((float*)d, (float*)d + len / 8 * 2);
                b->Unlock();
                return true;
            }

        private:
            ComPtr<IMFSample> read(DWORD stream, Ticks& at) {
                for (;;) {
                    DWORD flags = 0;
                    LONGLONG t = 0;
                    ComPtr<IMFSample> s;
                    if (FAILED(m_reader->ReadSample(stream, 0, nullptr, &flags, &t, &s)) ||
                        (flags & MF_SOURCE_READERF_ENDOFSTREAM))
                        return nullptr;
                    if (s) {
                        at = t;
                        return s;
                    }
                }
            }

            ComPtr<IMFSourceReader> m_reader;
            bool m_sound = false;
        };

        class Output {
        public:
            VideoFormat fmt;
            std::wstring path;
            std::string error;

            bool start() {
                return m_encoder.open(fmt, error);
            }

            bool frame(std::vector<uint8_t> const& bgra, Ticks at) {
                m_nv12.resize((size_t)fmt.width * fmt.height * 3 / 2);
                bgraToNv12(bgra.data(), fmt.width, fmt.height, m_nv12.data());
                if (!m_encoder.encode(m_nv12.data(), at, m_video)) {
                    error = "the video encoder stopped";
                    return false;
                }
                return flush(false);
            }

            void sound(float const* stereo, size_t frames) {
                m_audio.insert(m_audio.end(), stereo, stereo + frames * 2);
            }

            size_t soundFrames() const {
                return m_audioAt + m_audio.size() / 2;
            }

            void dropSound(size_t frames) {
                m_audio.resize(m_audio.size() - std::min(frames * 2, m_audio.size()));
            }

            void fadeTail(size_t frames) {
                size_t n = std::min(frames, m_audio.size() / 2);
                for (size_t i = 0; i < n; ++i)
                    for (int k = 1; k <= 2; ++k)
                        m_audio[m_audio.size() - i * 2 - k] *= (float)i / n;
            }

            bool finish(Ticks end) {
                m_encoder.drain(m_video);
                m_end = end;
                return flush(true) && m_file.finish(error);
            }

        private:
            bool flush(bool all) {
                if (!m_open) {
                    if (m_encoder.header().empty())
                        return !all;
                    m_open = m_file.open(path, fmt, m_encoder.header(), {"Everything"}, error);
                    if (!m_open)
                        return false;
                }
                size_t n = all ? m_video.size() : m_video.empty() ? 0 : m_video.size() - 1;
                for (size_t i = 0; i < n; ++i) {
                    Ticks next = i + 1 < m_video.size() ? m_video[i + 1]->pts : m_end;
                    if (!m_file.video(*m_video[i], m_video[i]->pts, next - m_video[i]->pts))
                        break;
                }
                m_video.erase(m_video.begin(), m_video.begin() + n);
                size_t keep = all ? 0 : 4800, ready = m_audio.size() / 2;
                size_t send = ready > keep ? ready - keep : 0;
                if (!all)
                    send = send / 1024 * 1024;
                if (send) {
                    m_file.audio(0, m_audio.data(), send, m_audioAt * kSecond / 48000);
                    m_audio.erase(m_audio.begin(), m_audio.begin() + send * 2);
                    m_audioAt += send;
                }
                return true;
            }

            H264Encoder m_encoder;
            Mp4Writer m_file;
            std::vector<uint8_t> m_nv12;
            std::vector<PacketPtr> m_video;
            std::vector<float> m_audio;
            size_t m_audioAt = 0;
            Ticks m_end = 0;
            bool m_open = false;
        };
    }

    ClipName parseClipName(std::string const& stem) {
        ClipName n;
        n.level = stem;
        auto last = stem.rfind(" - ");
        auto mid = last == std::string::npos || !last ? last : stem.rfind(" - ", last - 1);
        if (mid == std::string::npos)
            return n;
        n.level = stem.substr(0, mid);
        n.what = stem.substr(mid + 3, last - mid - 3);
        n.when = stem.substr(last + 3);
        if (n.what == "Complete")
            n.percent = 100;
        else if (n.what.ends_with("% new best"))
            n.percent = std::atoi(n.what.c_str());
        return n;
    }

    std::map<std::string, std::vector<MontageClip>> progressClips(std::wstring const& folder) {
        std::map<std::string, std::vector<MontageClip>> out;
        std::error_code ec;
        for (auto it = fs::directory_iterator(folder, ec); !ec && it != fs::directory_iterator();
             it.increment(ec)) {
            if (it->path().extension() != L".mp4")
                continue;
            auto n = parseClipName(narrow(it->path().stem().wstring()));
            if (n.percent)
                out[n.level].push_back(
                    {it->path().wstring(), std::to_string(n.percent) + "%", n.when, n.percent}
                );
        }
        for (auto it = out.begin(); it != out.end();) {
            auto& v = it->second;
            std::sort(v.begin(), v.end(), [](auto& a, auto& b) {
                return a.percent != b.percent ? a.percent < b.percent : a.when < b.when;
            });
            auto same = [](auto& a, auto& b) {
                return a.percent == b.percent;
            };
            v.erase(std::unique(v.begin(), v.end(), same), v.end());
            it = v.size() < 2 ? out.erase(it) : std::next(it);
        }
        return out;
    }

    namespace {
        class Montage {
        public:
            Montage(std::wstring const& path, std::atomic<float>& progress) : m_progress(progress) {
                m_out.path = path;
            }

            bool make(std::vector<MontageClip> const& clips, int mbps) {
                if (!measure(clips, mbps))
                    return false;
                if (!m_out.start())
                    return fail(m_out.error);
                for (size_t i = 0; i < clips.size(); ++i)
                    if (m_starts[i] >= 0 && !add(clips[i], m_starts[i]))
                        return fail(m_out.error);
                if (!m_end)
                    return fail("couldn't read the clips");
                if (!m_out.finish(m_end))
                    return fail(m_out.error);
                m_progress = 1;
                return true;
            }

            std::string error;

        private:
            bool fail(std::string why) {
                error = std::move(why);
                return false;
            }

            bool measure(std::vector<MontageClip> const& clips, int mbps) {
                m_starts.assign(clips.size(), -1);
                for (size_t i = 0; i < clips.size(); ++i) {
                    Clip c;
                    if (!c.open(clips[i].path))
                        continue;
                    m_starts[i] =
                        clips[i].percent == 100 ? 0 : std::max<Ticks>(0, c.length - secs(kDeathSeconds));
                    m_total += c.length - m_starts[i];
                    m_out.fmt = {c.width, c.height, c.fps, std::clamp(mbps, 1, 150)};
                }
                m_canvas.resize((size_t)m_out.fmt.width * m_out.fmt.height * 4);
                return m_total || fail("couldn't open the clips");
            }

            bool add(MontageClip const& clip, Ticks start) {
                Clip c;
                if (!c.open(clip.path))
                    return true;
                if (start)
                    c.seek(start);
                Ticks const base = m_end, frame = kSecond / c.fps;
                m_soundBase = m_out.soundFrames();
                m_moreSound = c.sound(m_pcm, m_soundAt);
                Ticks at = 0;
                while (c.frame(m_raw, at)) {
                    if (at < start)
                        continue;
                    fit(c);
                    drawLabel(clip.label, (double)(at - start) / kSecond);
                    addSound(c, start, at + frame);
                    if (!m_out.frame(m_canvas, base + at - start))
                        return false;
                    m_end = base + at - start + frame;
                    m_progress = (float)((double)m_end / m_total);
                }
                if (m_end != base) {
                    addSound(c, start, start + m_end - base);
                    matchSound();
                }
                return true;
            }

            void fit(Clip const& c) {
                auto const& fmt = m_out.fmt;
                if (c.width == fmt.width && c.height == fmt.height) {
                    m_canvas.swap(m_raw);
                    return;
                }
                float scale = std::min((float)fmt.width / c.width, (float)fmt.height / c.height);
                Box b{0, 0, (int)std::lround(c.width * scale), (int)std::lround(c.height * scale)};
                b.x = (fmt.width - b.w) / 2;
                b.y = (fmt.height - b.h) / 2;
                std::fill(m_canvas.begin(), m_canvas.end(), (uint8_t)0);
                resize(
                    m_raw.data(), c.width, c.height, 0, 0, (float)c.width, (float)c.height, m_canvas.data(),
                    fmt.width, b
                );
            }

            void drawLabel(std::string const& text, double shown) {
                if (shown >= kLabelSeconds)
                    return;
                auto const& fmt = m_out.fmt;
                Item label;
                label.content = text;
                label.x = .5f;
                label.y = .1f;
                label.size = fmt.height > fmt.width ? .06f : .12f;
                label.background = false;
                label.opacity = (float)std::clamp((kLabelSeconds - shown) * 3, 0.0, 1.0);
                m_overlay.drawItem(m_canvas.data(), fmt.width, fmt.height, 0, label, {});
            }

            void silence(int64_t frames) {
                std::vector<float> gap((size_t)frames * 2, 0.f);
                m_out.sound(gap.data(), (size_t)frames);
            }

            void addSound(Clip& c, Ticks start, Ticks until) {
                while (m_moreSound && m_soundAt < until) {
                    int64_t to = (m_soundAt - start) * 48000 / kSecond;
                    int64_t have = (int64_t)(m_out.soundFrames() - m_soundBase);
                    if (to > have + 480)
                        silence(to - have);
                    size_t frames = m_pcm.size() / 2;
                    size_t skip = to < have - 480 ? std::min<size_t>(have - to, frames) : 0;
                    for (size_t k = skip; k < frames; ++k) {
                        float fade = std::min(1.f, (have + (float)(k - skip)) / 960);
                        m_pcm[k * 2] *= fade;
                        m_pcm[k * 2 + 1] *= fade;
                    }
                    m_out.sound(m_pcm.data() + skip * 2, frames - skip);
                    m_moreSound = c.sound(m_pcm, m_soundAt);
                }
            }

            void matchSound() {
                int64_t missing = m_end * 48000 / kSecond - (int64_t)m_out.soundFrames();
                if (missing < 0)
                    m_out.dropSound((size_t)-missing);
                m_out.fadeTail(960);
                if (missing > 0)
                    silence(missing);
            }

            Output m_out;
            Overlay m_overlay;
            std::atomic<float>& m_progress;
            std::vector<Ticks> m_starts;
            std::vector<uint8_t> m_raw, m_canvas;
            std::vector<float> m_pcm;
            Ticks m_total = 0, m_end = 0, m_soundAt = 0;
            size_t m_soundBase = 0;
            bool m_moreSound = false;
        };
    }

    bool makeMontage(
        std::vector<MontageClip> const& clips, std::wstring const& path, int mbps,
        std::atomic<float>& progress, std::string& error
    ) {
        Montage montage(path, progress);
        bool ok = montage.make(clips, mbps);
        error = montage.error;
        return ok;
    }
}
