#include "Card.hpp"
#include "Gdi.hpp"
#include "Vertical.hpp"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace gdclip {
    namespace {
        constexpr double kDelay = .3, kSlide = .45;

        std::string commas(int n) {
            std::string s = std::to_string(n);
            for (int i = (int)s.size() - 3; i > 0; i -= 3)
                s.insert(i, ",");
            return s;
        }

        class Sticker {
        public:
            Sticker(Image const& card, Box box) : m_box(box) {
                m_box.x &= ~1;
                m_box.y &= ~1;
                int const w = box.w, h = box.h;
                m_y.resize((size_t)w * h * 2);
                m_uv.resize((size_t)w * h * 3 / 4);
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < w; ++x) {
                        uint8_t const* p = &card.bgra[((size_t)y * w + x) * 4];
                        int16_t* out = &m_y[((size_t)y * w + x) * 2];
                        out[0] = (int16_t)(16 * p[3] / 255 + (8 * p[0] + 79 * p[1] + 23 * p[2]) / 128);
                        out[1] = p[3];
                    }
                for (int y = 0; y < h / 2; ++y)
                    for (int x = 0; x < w / 2; ++x) {
                        int sum[4]{};
                        for (int j = 0; j < 2; ++j)
                            for (int i = 0; i < 2; ++i)
                                for (int k = 0; k < 4; ++k)
                                    sum[k] += card.bgra[((size_t)(y * 2 + j) * w + x * 2 + i) * 4 + k];
                        int16_t* out = &m_uv[((size_t)y * (w / 2) + x) * 3];
                        int grey = 128 * sum[3] / 255;
                        out[0] = (int16_t)((grey + (56 * sum[0] - 43 * sum[1] - 13 * sum[2]) / 128) / 4);
                        out[1] = (int16_t)((grey + (-5 * sum[0] - 51 * sum[1] + 56 * sum[2]) / 128) / 4);
                        out[2] = (int16_t)(sum[3] / 4);
                    }
            }

            void draw(uint8_t* nv12, int fw, int fh, int shift, float opacity) const {
                int const w = m_box.w, h = m_box.h, left = m_box.x + (shift & ~1);
                int const o = std::clamp((int)(opacity * 256), 0, 256);
                auto mix = [o](uint8_t& dst, int color, int alpha) {
                    int a = alpha * o >> 8;
                    dst = (uint8_t)std::clamp((color * o >> 8) + (dst * (255 - a) + 127) / 255, 0, 255);
                };
                int const from = std::max(0, -left), to = std::min(w, fw - left);
                for (int y = 0; y < h; ++y)
                    for (int x = from; x < to; ++x) {
                        int16_t const* s = &m_y[((size_t)y * w + x) * 2];
                        if (s[1])
                            mix(nv12[(size_t)(m_box.y + y) * fw + left + x], s[0], s[1]);
                    }
                uint8_t* uv = nv12 + (size_t)fw * fh;
                for (int y = 0; y < h / 2; ++y)
                    for (int x = from / 2; x < to / 2; ++x) {
                        int16_t const* s = &m_uv[((size_t)y * (w / 2) + x) * 3];
                        uint8_t* d = &uv[(size_t)(m_box.y / 2 + y) * fw + left + x * 2];
                        if (s[2]) {
                            mix(d[0], s[0], s[2]);
                            mix(d[1], s[1], s[2]);
                        }
                    }
            }

        private:
            Box m_box;
            std::vector<int16_t> m_y, m_uv;
        };

        class Frames {
        public:
            bool open(std::wstring const& path, int w, int h) {
                m_w = w;
                m_h = h;
                if (FAILED(MFCreateSourceReaderFromURL(path.c_str(), nullptr, &m_reader)))
                    return false;
                ComPtr<IMFMediaType> t;
                MFCreateMediaType(&t);
                t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
                t->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
                return SUCCEEDED(m_reader->SetCurrentMediaType(kVideo, nullptr, t.Get()));
            }

            bool next(std::vector<uint8_t>& nv12) {
                ComPtr<IMFSample> s;
                while (!s) {
                    DWORD flags = 0;
                    if (FAILED(m_reader->ReadSample(kVideo, 0, nullptr, &flags, nullptr, &s)) ||
                        (flags & MF_SOURCE_READERF_ENDOFSTREAM))
                        return false;
                }
                ComPtr<IMFMediaType> t;
                UINT32 stride = 0;
                m_reader->GetCurrentMediaType(kVideo, &t);
                if (!t || FAILED(t->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride)) || (int)stride < m_w)
                    stride = m_w;
                ComPtr<IMFMediaBuffer> b;
                BYTE* d;
                DWORD len = 0;
                if (FAILED(s->ConvertToContiguousBuffer(&b)) || FAILED(b->Lock(&d, nullptr, &len)))
                    return false;
                size_t rows = len * 2 / 3 / stride;
                bool ok = rows >= (size_t)m_h;
                nv12.resize((size_t)m_w * m_h * 3 / 2);
                for (int y = 0; ok && y < m_h * 3 / 2; ++y)
                    memcpy(&nv12[(size_t)y * m_w], d + (y < m_h ? y : rows + y - m_h) * stride, m_w);
                b->Unlock();
                return ok;
            }

        private:
            static constexpr DWORD kVideo = (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM;
            ComPtr<IMFSourceReader> m_reader;
            int m_w = 0, m_h = 0;
        };
    }

    namespace {
        struct Line {
            std::wstring text;
            Gdiplus::Font* font;
            Gdiplus::Color color;
            float height;
        };

        std::string attemptsLine(CardInfo const& info) {
            if (info.attempts <= 0)
                return info.difficulty;
            return info.difficulty + (info.difficulty.empty() ? "" : ", ") + commas(info.attempts) +
                   (info.attempts == 1 ? " attempt" : " attempts");
        }

        float widest(std::vector<Line> const& lines, Gdiplus::StringFormat const& format) {
            using namespace Gdiplus;
            Bitmap tiny(4, 4, PixelFormat32bppPARGB);
            Graphics g(&tiny);
            g.SetTextRenderingHint(TextRenderingHintAntiAlias);
            float w = 0;
            for (auto const& l : lines) {
                RectF r;
                g.MeasureString(l.text.c_str(), -1, l.font, PointF(0, 0), &format, &r);
                w = std::max(w, r.Width);
            }
            return std::ceil(w) + 2;
        }

        void drawFace(Gdiplus::Graphics& g, Image const& face, float x, float size, float cardH) {
            using namespace Gdiplus;
            Bitmap pic(
                face.width, face.height, face.width * 4, PixelFormat32bppPARGB, (BYTE*)face.bgra.data()
            );
            float s = std::min(size / face.width, size / face.height);
            float w = face.width * s, h = face.height * s;
            g.DrawImage(&pic, RectF(x + (size - w) / 2, (cardH - h) / 2, w, h));
        }
    }

    Image makeCard(CardInfo const& info, Config const& cfg, int fw, int fh) {
        using namespace Gdiplus;
        GdiSession gdi;
        int const h = std::clamp((int)(cfg.cardSize * std::min(fw, fh)), 24, fh / 2) & ~1;
        float const H = (float)h, pad = H * .17f;

        FontFamily family(L"Bahnschrift"), fallback(L"Segoe UI");
        FontFamily const* use = family.IsAvailable() ? &family : &fallback;
        Font big(use, H * .28f, FontStyleBold, UnitPixel);
        Font little(use, H * .185f, FontStyleRegular, UnitPixel);

        std::vector<Line> lines{{widen(info.name), &big, Color(255, 255, 255), H * .32f}};
        if (!info.creator.empty())
            lines.push_back({widen("by " + info.creator), &little, Color(255, 158, 92), H * .225f});
        if (auto last = attemptsLine(info); !last.empty())
            lines.push_back({widen(last), &little, Color(214, 204, 206), H * .225f});
        float textH = 0;
        for (auto const& l : lines)
            textH += l.height;

        StringFormat plain(StringFormat::GenericTypographic());
        plain.SetFormatFlags(plain.GetFormatFlags() | StringFormatFlagsNoWrap);
        plain.SetTrimming(StringTrimmingEllipsisCharacter);
        plain.SetLineAlignment(StringAlignmentCenter);

        float const face = info.face ? H * .66f : 0, textX = pad + (info.face ? face + pad * .8f : 0);
        float const textW = std::min(widest(lines, plain), fw * (fh > fw ? .9f : .5f) - textX - pad);

        Image out;
        out.width = (int)std::ceil(textX + textW + pad * 1.2f) + 1 & ~1;
        out.height = h;
        out.bgra.assign((size_t)out.width * h * 4, 0);
        Bitmap bmp(out.width, h, out.width * 4, PixelFormat32bppPARGB, out.bgra.data());
        Graphics g(&bmp);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
        g.SetTextRenderingHint(TextRenderingHintAntiAlias);

        GraphicsPath bg;
        roundRect(bg, 0, 0, (float)out.width, H, H * .18f);
        SolidBrush dark(Color(215, 20, 16, 18));
        g.FillPath(&dark, &bg);
        if (info.face)
            drawFace(g, *info.face, pad, face, H);
        float y = (H - textH) / 2;
        for (auto const& l : lines) {
            SolidBrush brush(l.color);
            g.DrawString(l.text.c_str(), -1, l.font, RectF(textX, y, textW, l.height), &plain, &brush);
            y += l.height;
        }
        return out;
    }

    Box cardBox(Config const& cfg, Image const& card, int fw, int fh) {
        Box area = fh > fw ? gameBox(cfg, fw, fh) : Box{0, 0, fw, fh};
        Box b = place(cfg.cardX, cfg.cardY, card.width, card.height, area.w, area.h);
        b.y += area.y;
        std::vector<Box> taken;
        if (cfg.heart != (int)HeartSource::Off)
            taken.push_back(heartBox(cfg, fw, fh));
        if (cfg.cam)
            taken.push_back(webcamBox(cfg, fw, fh, 16 / 9.f));
        bool const low = cfg.cardY >= .5f;
        for (int pass = 0; pass < 2; ++pass)
            for (auto const& t : taken)
                if (b.x < t.x + t.w && t.x < b.x + b.w && b.y < t.y + t.h && t.y < b.y + b.h)
                    b.y = low ? t.y - b.h - fh / 80 : t.y + t.h + fh / 80;
        b.y = std::clamp(b.y, 0, fh - b.h);
        return b;
    }

    Box drawCard(uint8_t* bgra, int w, int h, CardInfo const& info, Config const& cfg) {
        Image const card = makeCard(info, cfg, w, h);
        Box const b = cardBox(cfg, card, w, h);
        for (int y = 0; y < b.h; ++y)
            for (int x = 0; x < b.w && b.x + x < w; ++x) {
                uint8_t const* s = &card.bgra[((size_t)y * b.w + x) * 4];
                uint8_t* d = bgra + ((size_t)(b.y + y) * w + b.x + x) * 4;
                for (int k = 0; k < 3; ++k)
                    d[k] = (uint8_t)std::min(255, s[k] + d[k] * (255 - s[3]) / 255);
            }
        return b;
    }

    static bool redrawStart(
        std::wstring const& source, VideoFormat const& fmt, std::vector<uint8_t> const& header,
        std::vector<PacketPtr> const& part, CardInfo const& info, Config const& cfg, bool gpu,
        std::vector<PacketPtr>& out, std::string& error
    ) {
        Frames frames;
        if (!frames.open(source, fmt.width, fmt.height)) {
            error = "couldn't read the start of the clip";
            return false;
        }
        H264Encoder enc;
        if (!enc.open(fmt, error, gpu))
            return false;
        error = "the encoder settings didn't match";

        Image const card = makeCard(info, cfg, fmt.width, fmt.height);
        Box const box = cardBox(cfg, card, fmt.width, fmt.height);
        Sticker const sticker(card, box);
        int away = 0;
        if (cfg.cardX < .5f)
            away = -(box.x + box.w);
        else if (cfg.cardX > .5f)
            away = fmt.width - box.x;
        Ticks const start = part.front()->pts;
        double const leave = kDelay + kSlide + cfg.cardSeconds;
        std::vector<uint8_t> nv12;
        for (auto const& packet : part) {
            if (!frames.next(nv12))
                return false;
            double t = (double)(packet->pts - start) / kSecond;
            double in = std::clamp((t - kDelay) / kSlide, 0., 1.);
            double gone = std::clamp((t - leave) / kSlide, 0., 1.);
            float hidden = (float)(std::pow(1 - in, 3) + std::pow(gone, 3));
            if (hidden < 1)
                sticker.draw(
                    nv12.data(), fmt.width, fmt.height, (int)(away * hidden), away ? 1.f : 1 - hidden
                );
            if (!enc.encode(nv12.data(), packet->pts - start, out))
                return false;
            if (!enc.header().empty() && enc.header() != header)
                return false;
        }
        enc.drain(out);
        return enc.header() == header && out.size() == part.size() && out[0]->key;
    }

    bool burnCard(
        VideoFormat const& fmt, std::vector<uint8_t> const& header, std::vector<PacketPtr>& video,
        CardInfo const& info, Config const& cfg, std::wstring const& temp, std::string& error
    ) {
        Ticks const start = video.front()->pts;
        double const gone = kDelay + kSlide + cfg.cardSeconds + kSlide;
        size_t cut = 1;
        while (cut < video.size() && !(video[cut]->key && video[cut]->pts - start >= secs(gone)))
            ++cut;
        std::vector<PacketPtr> const part(video.begin(), video.begin() + cut);
        if (!writeMp4(temp, fmt, header, part, {}, error))
            return false;

        std::vector<PacketPtr> out;
        bool done = false;
        for (bool gpu : {true, false}) {
            out.clear();
            done = redrawStart(temp, fmt, header, part, info, cfg, gpu, out, error);
            if (done)
                break;
        }
        DeleteFileW(temp.c_str());
        if (!done)
            return false;
        error.clear();
        for (size_t i = 0; i < cut; ++i) {
            auto p = std::make_shared<Packet>(*out[i]);
            p->pts = part[i]->pts;
            video[i] = std::move(p);
        }
        return true;
    }
}
