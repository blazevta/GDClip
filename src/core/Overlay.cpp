#include "Overlay.hpp"
#include "Gdi.hpp"
#include "Sampling.hpp"
#include <array>

namespace gdclip {
    Box place(float cx, float cy, int w, int h, int fw, int fh) {
        int m = fh / 50;
        if (fh > fw && w >= fw)
            m = 0;
        int x = std::clamp(
            (int)(cx * fw - w / 2.f), std::min(m, (fw - w) / 2), std::max(fw - w - m, (fw - w) / 2)
        );
        int y = std::clamp(
            (int)(cy * fh - h / 2.f), std::min(m, (fh - h) / 2), std::max(fh - h - m, (fh - h) / 2)
        );
        return {x, y, w, h};
    }

    static void blend(uint8_t* bgra, int fw, Box b, uint8_t const* premultiplied, float opacity) {
        int o = std::clamp((int)(opacity * 256), 0, 256);
        for (int y = 0; y < b.h; ++y) {
            uint8_t* dst = bgra + ((size_t)(b.y + y) * fw + b.x) * 4;
            uint8_t const* src = premultiplied + (size_t)y * b.w * 4;
            for (int x = 0; x < b.w; ++x, dst += 4, src += 4) {
                int a = src[3] * o >> 8;
                if (!a)
                    continue;
                for (int k = 0; k < 3; ++k)
                    dst[k] = (uint8_t)std::min(255, (src[k] * o >> 8) + (dst[k] * (255 - a) + 127) / 255);
            }
        }
    }

    Box webcamBox(Config const& cfg, int fw, int fh, float aspect) {
        int h = std::clamp((int)(cfg.camSize * fh), 16, fh);
        int w = cfg.camShape == (int)CamShape::Circle ? h : std::min((int)(h * aspect), fw);
        return place(cfg.camX, cfg.camY, w, h, fw, fh);
    }

    Box heartBox(Config const& cfg, int fw, int fh) {
        int h = std::clamp((int)(cfg.heartSize * fh), 16, fh);
        int w = std::min((int)(h * (cfg.heartGraph ? 2.9f : 1.75f)), fw);
        return place(cfg.heartX, cfg.heartY, w, h, fw, fh);
    }

    int Stats::cps(Ticks at) const {
        int n = 0;
        for (auto it = presses.rbegin(); it != presses.rend() && *it > at - kSecond; ++it)
            if (*it <= at)
                ++n;
        return n;
    }

    std::vector<std::string> const& overlayFonts() {
        static std::vector<std::string> const f{"Bahnschrift", "Segoe UI Black", "Impact",
                                                "Consolas",    "Comic Sans MS",  "Georgia"};
        return f;
    }

    std::vector<Rgb> const& overlayColors() {
        static std::vector<Rgb> const c{{255, 255, 255, "White"}, {255, 122, 38, "Blaze orange"},
                                        {255, 70, 70, "Red"},     {255, 214, 64, "Yellow"},
                                        {120, 230, 110, "Green"}, {90, 200, 255, "Sky blue"},
                                        {255, 130, 200, "Pink"},  {20, 16, 18, "Black"}};
        return c;
    }

    std::string fillTokens(std::string const& text, DrawContext const& ctx) {
        static Stats const empty;
        Stats const& s = ctx.stats ? *ctx.stats : empty;
        auto clock = [](Ticks t, bool tenths) {
            t = std::max<Ticks>(t, 0);
            int sec = (int)(t / kSecond);
            char b[32];
            if (sec >= 3600)
                snprintf(b, sizeof b, "%d:%02d:%02d", sec / 3600, sec / 60 % 60, sec % 60);
            else if (tenths)
                snprintf(b, sizeof b, "%d:%02d.%d", sec / 60, sec % 60, (int)(t % kSecond / (kSecond / 10)));
            else
                snprintf(b, sizeof b, "%d:%02d", sec / 60, sec % 60);
            return std::string(b);
        };
        auto value = [&](std::string const& k) -> std::string {
            if (k == "level")
                return s.level;
            if (k == "creator")
                return s.creator;
            if (k == "attempt")
                return std::to_string(s.attempt);
            if (k == "percent")
                return std::to_string((int)s.percent);
            if (k == "best")
                return std::to_string(s.best);
            if (k == "deaths")
                return std::to_string(s.deaths);
            if (k == "clicks")
                return std::to_string(s.clicks);
            if (k == "cps")
                return std::to_string(s.cps(ctx.at));
            if (k == "fps")
                return std::to_string(s.fps);
            if (k == "bpm")
                return ctx.bpm ? std::to_string(ctx.bpm) : "--";
            if (k == "peak")
                return ctx.peak ? std::to_string(ctx.peak) : "--";
            if (k == "run")
                return clock(s.attemptStart ? ctx.at - s.attemptStart : 0, true);
            if (k == "session")
                return clock(s.sessionStart ? ctx.at - s.sessionStart : 0, false);
            if (k == "clock" || k == "date") {
                SYSTEMTIME t;
                GetLocalTime(&t);
                char b[32];
                if (k == "clock")
                    snprintf(b, sizeof b, "%02d:%02d", t.wHour, t.wMinute);
                else
                    snprintf(b, sizeof b, "%04d-%02d-%02d", t.wYear, t.wMonth, t.wDay);
                return b;
            }
            return "{" + k + "}";
        };
        std::string out;
        for (size_t i = 0; i < text.size();) {
            size_t e;
            if (text[i] == '\\' && i + 1 < text.size() && text[i + 1] == 'n') {
                out += '\n';
                i += 2;
            } else if (text[i] == '{' && (e = text.find('}', i)) != std::string::npos) {
                out += value(text.substr(i + 1, e - i - 1));
                i = e + 1;
            } else
                out += text[i++];
        }
        return out;
    }

    struct Overlay::Look {
        std::string key;
        std::wstring label;
        int w = 0, h = 0, frame = 0;
        ImagePtr page;
    };

    struct Overlay::Panel {
        std::string key;
        int w = 0, h = 0;
        std::vector<uint8_t> px;
        std::string file;
        std::unique_ptr<Gdiplus::Image> image;
        std::vector<int> delays;
        int total = 0;
        ImagePtr page;
        std::array<float, 24> voice{};
        Ticks voiceAt = 0;
        float glow[2]{};

        void loadPicture(std::string const& path);
        int frameAt(Ticks at) const;
        Look look(Item const& it, int unit, int fw, DrawContext const& ctx, Stats const& st);
        void paint(Look const& next, Item const& it, int unit, int fw, int fh, Stats const& st, Ticks at);
    };

    void Overlay::Panel::loadPicture(std::string const& path) {
        if (image && file == path)
            return;
        file = path;
        image = std::make_unique<Gdiplus::Image>(widen(path).c_str());
        delays.clear();
        total = 0;
        GUID dim = Gdiplus::FrameDimensionTime;
        UINT frames = image->GetLastStatus() == Gdiplus::Ok ? image->GetFrameCount(&dim) : 0;
        UINT size = frames > 1 ? image->GetPropertyItemSize(PropertyTagFrameDelay) : 0;
        if (!size)
            return;
        std::vector<uint8_t> mem(size);
        auto* prop = (Gdiplus::PropertyItem*)mem.data();
        if (image->GetPropertyItem(PropertyTagFrameDelay, size, prop) != Gdiplus::Ok)
            return;
        for (UINT i = 0; i < frames && i < prop->length / 4; ++i) {
            int ms = ((int*)prop->value)[i] * 10;
            delays.push_back(ms < 20 ? 100 : ms);
            total += delays.back();
        }
    }

    int Overlay::Panel::frameAt(Ticks at) const {
        if (!total)
            return 0;
        int frame = 0, t = (int)(at / 10'000 % total);
        while (frame + 1 < (int)delays.size() && t >= delays[frame])
            t -= delays[frame++];
        return frame;
    }

    Overlay::Look
    Overlay::Panel::look(Item const& it, int unit, int fw, DrawContext const& ctx, Stats const& st) {
        Look l;
        l.w = l.h = unit;
        l.key = std::to_string(it.type) + "|" + std::to_string(unit) + "|" + std::to_string(it.color) + "|" +
                std::to_string(it.font) + (it.background ? "|b|" : "||");
        switch ((ItemType)it.type) {
        case ItemType::Text: {
            std::string filled = fillTokens(it.content, ctx);
            l.label = widen(filled.empty() ? " " : filled);
            l.key += filled;
            break;
        }
        case ItemType::Browser:
            if (ctx.browser)
                l.page = ctx.browser->latest({it.content, it.pageWidth, it.pageHeight});
            l.w = std::clamp(unit * it.pageWidth / std::max(1, it.pageHeight), 4, fw);
            l.key += std::to_string((uintptr_t)l.page.get()) + "x" + std::to_string(l.w);
            break;
        case ItemType::Image:
            loadPicture(it.content);
            if (image->GetLastStatus() == Gdiplus::Ok && image->GetHeight())
                l.w = std::clamp((int)((int64_t)unit * image->GetWidth() / image->GetHeight()), 4, fw);
            l.frame = frameAt(ctx.at);
            l.key += it.content + "#" + std::to_string(l.frame);
            break;
        case ItemType::Progress:
            l.w = std::min(fw, unit * 14);
            l.key += std::to_string((int)(st.percent * l.w / 100)) + "/" + std::to_string(st.best);
            break;
        case ItemType::Clicks:
            l.w = unit * 21 / 10;
            for (int i = 0; i < 2; ++i)
                glow[i] = st.held[i] ? 1.f : std::max(0.f, glow[i] - .12f);
            l.key +=
                std::to_string((int)(std::max(glow[0], glow[1]) * 16)) + "," + std::to_string(st.cps(ctx.at));
            break;
        case ItemType::Voice:
            l.w = std::min(fw, unit * 3);
            if (std::llabs(ctx.at - voiceAt) > secs(.04)) {
                std::rotate(voice.begin(), voice.begin() + 1, voice.end());
                voice.back() = std::sqrt(std::clamp(ctx.mic, 0.f, 1.f));
                voiceAt = ctx.at;
            }
            l.key += std::to_string(voiceAt);
            break;
        }
        return l;
    }

    namespace {
        using namespace Gdiplus;

        Rgb const& itemColor(Item const& it) {
            auto const& all = overlayColors();
            return all[std::clamp(it.color, 0, (int)all.size() - 1)];
        }

        std::unique_ptr<FontFamily> itemFont(Item const& it) {
            auto const& all = overlayFonts();
            auto family =
                std::make_unique<FontFamily>(widen(all[std::clamp(it.font, 0, (int)all.size() - 1)]).c_str());
            if (!family->IsAvailable())
                family = std::make_unique<FontFamily>(L"Segoe UI");
            return family;
        }

        class ItemPainter {
        public:
            ItemPainter(Graphics& g, Item const& it, int w, int h)
                : g(g), it(it), W((float)w), H((float)h), rgb(itemColor(it)), color(255, rgb.r, rgb.g, rgb.b),
                  fill(color), shade(Color(190, 20, 16, 18)), mid(StringFormat::GenericTypographic()) {
                g.SetSmoothingMode(SmoothingModeAntiAlias);
                g.SetInterpolationMode(InterpolationModeHighQualityBilinear);
                g.SetPixelOffsetMode(PixelOffsetModeHalf);
                g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
                mid.SetAlignment(StringAlignmentCenter);
                mid.SetLineAlignment(StringAlignmentCenter);
            }

            void text(std::wstring const& label, FontFamily const& family, float em, int unit) {
                background(unit * .24f);
                GraphicsPath path(FillModeWinding), caps;
                RectF const area(-W, 0, W * 3, H);
                path.AddString(label.c_str(), -1, &family, FontStyleBold, em, area, &mid);
                std::wstring ref = L"H";
                for (wchar_t ch : label)
                    if (ch == L'\n')
                        ref += L"\nH";
                caps.AddString(ref.c_str(), -1, &family, FontStyleBold, em, area, &mid);
                RectF r;
                caps.GetBounds(&r);
                Matrix shift(1, 0, 0, 1, 0, (H - r.Height) / 2 - r.Y);
                path.Transform(&shift);
                if (!it.background) {
                    bool black = it.color == 7;
                    Pen pen(
                        black ? Color(220, 255, 255, 255) : Color(220, 12, 8, 10), std::max(2.f, em * .16f)
                    );
                    pen.SetLineJoin(LineJoinRound);
                    g.DrawPath(&pen, &path);
                }
                g.FillPath(&fill, &path);
            }

            void picture(Gdiplus::Image& img) {
                g.DrawImage(
                    &img, RectF(0, 0, W, H), 0, 0, (float)img.GetWidth(), (float)img.GetHeight(), UnitPixel
                );
            }

            void missing(wchar_t const* label) {
                GraphicsPath path;
                roundRect(path, 0, 0, W - 1, H - 1, H * .08f);
                g.FillPath(&shade, &path);
                SolidBrush soft(Color(255, 168, 150, 150));
                write(label, std::min(H * .2f, W * .13f), RectF(0, 0, W, H), soft);
            }

            void progress(float percent, int best) {
                background(H * .5f);
                float m = H * .2f, in = W - m * 2, t = std::clamp(percent / 100, 0.f, 1.f);
                if (in * t > 1) {
                    GraphicsPath bar;
                    roundRect(bar, m, m, std::max(in * t, H - m * 2), H - m * 2, H * .3f);
                    g.FillPath(&fill, &bar);
                }
                if (best > 0 && best < 100) {
                    SolidBrush mark(Color(255, 255, 236, 214));
                    g.FillRectangle(&mark, m + in * best / 100 - H * .05f, m * .5f, H * .1f, H - m);
                }
            }

            void clicks(float glow, int cps) {
                float right = W * .525f, kw = W * .475f - 1;
                SolidBrush ink(glow > .5f ? Color(255, 24, 14, 10) : color);
                key(0, kw, glow);
                write(L"CLICK", H * .25f, RectF(0, 0, kw, H), ink);
                key(right, kw, 0);
                write(std::to_wstring(cps).c_str(), H * .46f, RectF(right, H * .06f, kw, H * .6f), fill);
                write(L"CPS", H * .18f, RectF(right, H * .62f, kw, H * .28f), fill);
            }

            void voice(std::array<float, 24> const& levels) {
                background(H * .22f);
                float bw = (W - H * .3f) / levels.size();
                for (size_t i = 0; i < levels.size(); ++i) {
                    float bh = std::max(bw * .6f, levels[i] * H * .8f);
                    GraphicsPath bar;
                    roundRect(bar, H * .15f + i * bw, (H - bh) / 2, bw * .6f, bh, bw * .3f);
                    g.FillPath(&fill, &bar);
                }
            }

        private:
            void background(float r) {
                if (!it.background)
                    return;
                GraphicsPath path;
                roundRect(path, 0, 0, W - 1, H - 1, r);
                g.FillPath(&shade, &path);
            }

            void write(wchar_t const* s, float size, RectF where, Brush const& ink) {
                Font f(L"Bahnschrift", std::max(6.f, size), FontStyleBold, UnitPixel);
                g.DrawString(s, -1, &f, where, &mid, &ink);
            }

            void key(float x, float w, float glow) {
                GraphicsPath cap;
                roundRect(cap, x + 1, 1, w - 2, H - 3, H * .18f);
                g.FillPath(&shade, &cap);
                SolidBrush lit(Color((BYTE)(glow * 255), rgb.r, rgb.g, rgb.b));
                g.FillPath(&lit, &cap);
                Pen pen(color, std::max(1.5f, H * .035f));
                g.DrawPath(&pen, &cap);
            }

            Graphics& g;
            Item const& it;
            float const W, H;
            Rgb const& rgb;
            Color const color;
            SolidBrush fill, shade;
            StringFormat mid;
        };
    }

    void Overlay::Panel::paint(
        Look const& next, Item const& it, int unit, int fw, int fh, Stats const& st, Ticks at
    ) {
        auto const type = (ItemType)it.type;
        float const em = std::max(6.f, unit * .66f);
        std::unique_ptr<FontFamily> family;
        key = next.key;
        page = next.page;
        w = next.w;
        h = next.h;
        if (type == ItemType::Text) {
            family = itemFont(it);
            GraphicsPath probe;
            probe.AddString(
                next.label.c_str(), -1, family.get(), FontStyleBold, em, PointF(0, 0),
                StringFormat::GenericTypographic()
            );
            RectF r;
            probe.GetBounds(&r);
            int lines = 1 + (int)std::count(next.label.begin(), next.label.end(), L'\n');
            w = std::clamp((int)(r.Width + unit * .7f), 8, fw);
            h = std::min(fh, lines == 1 ? unit : (int)(em * 1.25f * lines + unit * .3f));
        }
        px.assign((size_t)w * h * 4, 0);
        Bitmap bmp(w, h, w * 4, PixelFormat32bppPARGB, px.data());
        Graphics g(&bmp);
        ItemPainter painter(g, it, w, h);

        switch (type) {
        case ItemType::Text:
            painter.text(next.label, *family, em, unit);
            break;
        case ItemType::Browser:
            if (page) {
                Bitmap src(
                    page->width, page->height, page->width * 4, PixelFormat32bppPARGB,
                    (BYTE*)page->bgra.data()
                );
                painter.picture(src);
            } else
                painter.missing(L"Web page");
            break;
        case ItemType::Image:
            if (image->GetLastStatus() == Ok) {
                GUID dim = FrameDimensionTime;
                if (total)
                    image->SelectActiveFrame(&dim, next.frame);
                painter.picture(*image);
            } else
                painter.missing(L"No picture");
            break;
        case ItemType::Progress:
            painter.progress(st.percent, st.best);
            break;
        case ItemType::Clicks:
            painter.clicks(std::max(glow[0], glow[1]), st.cps(at));
            break;
        case ItemType::Voice:
            painter.voice(voice);
            break;
        }
        g.Flush(FlushIntentionSync);
    }

    Overlay::Overlay() {
        GdiplusStartupInput in;
        GdiplusStartup(&m_gdi, &in, nullptr);
    }

    Overlay::~Overlay() {
        m_panels.clear();
        GdiplusShutdown(m_gdi);
    }

    void Overlay::drawWebcam(uint8_t* bgra, int fw, int fh, Image const& cam, Config const& cfg) {
        if (cam.width < 2 || cam.height < 2)
            return;
        Box const b = webcamBox(cfg, fw, fh, (float)cam.width / cam.height);
        float const scale = std::min((float)cam.width / b.w, (float)cam.height / b.h);
        float const ox = (cam.width - b.w * scale) / 2, oy = (cam.height - b.h * scale) / 2;
        float const border = cfg.camBorder ? std::max(2.f, fh / 360.f) : 0.f;
        float radius = 0;
        if (cfg.camShape == (int)CamShape::Circle)
            radius = b.h / 2.f;
        else if (cfg.camShape == (int)CamShape::Rounded)
            radius = b.h * .09f;

        Columns cols(b.w);
        for (int x = 0; x < b.w; ++x) {
            int from = cfg.camMirror ? b.w - 1 - x : x;
            cols.set(x, std::clamp(ox + (from + .5f) * scale - .5f, 0.f, cam.width - 1.001f));
        }
        auto edgeDistance = [&](int x, int y) {
            float qx = std::abs(x + .5f - b.w / 2.f) - (b.w / 2.f - radius);
            float qy = std::abs(y + .5f - b.h / 2.f) - (b.h / 2.f - radius);
            float ax = std::max(qx, 0.f), ay = std::max(qy, 0.f);
            return std::min(std::max(qx, qy), 0.f) + std::sqrt(ax * ax + ay * ay) - radius;
        };
        auto drawEdge = [&](uint8_t* dst, Rows const& rows, int x, float d) {
            static constexpr int kOrange[3] = {38, 122, 255};
            int cover = (int)(std::clamp(.5f - d, 0.f, 1.f) * 256);
            int edge = (int)(std::clamp(d + border + .5f, 0.f, 1.f) * 256);
            for (int k = 0; k < 3; ++k) {
                int v = rows.channel(cols, x, k);
                if (border > 0)
                    v = (v * (256 - edge) + kOrange[k] * edge) >> 8;
                dst[k] = (uint8_t)((dst[k] * (256 - cover) + v * cover) >> 8);
            }
        };
        splitRows(b.h, [&](int first, int last) {
            for (int y = first; y < last; ++y) {
                Rows rows(
                    cam.bgra.data(), cam.width,
                    std::clamp(oy + (y + .5f) * scale - .5f, 0.f, cam.height - 1.001f)
                );
                uint8_t* dst = bgra + ((size_t)(b.y + y) * fw + b.x) * 4;
                int inside = 0;
                while (inside < b.w / 2 && edgeDistance(inside, y) > -border - .5f)
                    ++inside;
                for (int x = 0; x < b.w; ++x, dst += 4) {
                    if (x >= inside && x < b.w - inside)
                        rows.sample(cols, x, dst);
                    else if (float d = edgeDistance(x, y); d < .5f)
                        drawEdge(dst, rows, x, d);
                }
            }
        });
    }

    void Overlay::drawPeak(uint8_t* bgra, int fw, int fh, Config const& cfg, DrawContext const& ctx) {
        if (!cfg.heartPeak || !ctx.peak || !ctx.stats || !ctx.stats->wonAt || ctx.at < ctx.stats->wonAt)
            return;
        Box heart = heartBox(cfg, fw, fh);
        Item i;
        i.content = "Peaked at {peak} bpm";
        i.size = cfg.heartSize * .5f;
        i.color = 2;
        float h = i.size * fh, gap = h * .25f;
        bool above = heart.y + heart.h / 2 > fh / 2;
        i.x = (heart.x + heart.w / 2.f) / fw;
        i.y = (above ? heart.y - gap - h / 2 : heart.y + heart.h + gap + h / 2) / fh;
        drawItem(bgra, fw, fh, -1, i, ctx);
    }

    static float heartbeat(int bpm, Ticks at) {
        if (bpm <= 0)
            return 0;
        double period = 60.0 / bpm, phase = std::fmod((double)at / kSecond, period) / period;
        return (float)std::exp(-phase * 6);
    }

    static void paintHeart(Gdiplus::Graphics& g, float H, float beat) {
        using namespace Gdiplus;
        float s = H * (.40f + .07f * beat), cx = H * .42f, cy = H * .53f;
        GraphicsPath heart;
        heart.AddBezier(cx, cy + s * .48f, cx - s * .75f, cy, cx - s * .5f, cy - s * .62f, cx, cy - s * .22f);
        heart.AddBezier(cx, cy - s * .22f, cx + s * .5f, cy - s * .62f, cx + s * .75f, cy, cx, cy + s * .48f);
        SolidBrush red(Color(255, 255, (BYTE)(58 + 50 * beat), 62));
        g.FillPath(&red, &heart);
    }

    static void paintBpm(Gdiplus::Graphics& g, float H, int bpm) {
        using namespace Gdiplus;
        FontFamily family(L"Bahnschrift"), fallback(L"Segoe UI");
        Font num(family.IsAvailable() ? &family : &fallback, H * .52f, FontStyleBold, UnitPixel);
        StringFormat fmt(StringFormat::GenericTypographic());
        fmt.SetAlignment(StringAlignmentCenter);
        fmt.SetLineAlignment(StringAlignmentCenter);
        SolidBrush white(Color(255, 255, 255, 255));
        std::wstring text = bpm > 0 ? std::to_wstring(bpm) : L"--";
        g.DrawString(text.c_str(), -1, &num, RectF(H * .72f, H * .04f, H * .95f, H), &fmt, &white);
    }

    static void
    paintGraph(Gdiplus::Graphics& g, float W, float H, std::vector<Heart::Sample> const& history, Ticks at) {
        using namespace Gdiplus;
        Ticks const span = secs(30);
        std::vector<Heart::Sample> shown;
        for (auto const& p : history)
            if (p.at > at - span && p.at <= at)
                shown.push_back(p);
        if (shown.size() < 2)
            return;

        auto [low, high] =
            std::minmax_element(shown.begin(), shown.end(), [](auto& a, auto& b) { return a.bpm < b.bpm; });
        int lo = low->bpm, hi = high->bpm;
        if (hi - lo < 16) {
            int mid = (hi + lo) / 2;
            lo = mid - 8;
            hi = mid + 8;
        }
        float x0 = H * 1.78f, x1 = W - H * .2f, y0 = H * .22f, y1 = H * .78f;
        std::vector<PointF> pts;
        for (auto const& p : shown)
            pts.emplace_back(
                x1 - (x1 - x0) * (float)(at - p.at) / span, y1 - (y1 - y0) * (p.bpm - lo) / (float)(hi - lo)
            );
        Pen pen(Color(255, 255, 122, 38), std::max(1.5f, H * .035f));
        pen.SetLineJoin(LineJoinRound);
        g.DrawLines(&pen, pts.data(), (INT)pts.size());
    }

    void Overlay::drawHeart(
        uint8_t* bgra, int fw, int fh, int bpm, std::vector<Heart::Sample> const& history, Ticks at,
        Config const& cfg
    ) {
        Box b = heartBox(cfg, fw, fh);
        if (m_panelW != b.w || m_panelH != b.h || std::llabs(at - m_panelAt) > secs(.05)) {
            using namespace Gdiplus;
            m_panelW = b.w;
            m_panelH = b.h;
            m_panelAt = at;
            m_panel.assign((size_t)b.w * b.h * 4, 0);
            Bitmap bmp(b.w, b.h, b.w * 4, PixelFormat32bppPARGB, m_panel.data());
            Graphics g(&bmp);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
            float W = (float)b.w, H = (float)b.h;
            GraphicsPath bg;
            roundRect(bg, 0, 0, W - 1, H - 1, H * .22f);
            SolidBrush dark(Color(200, 20, 16, 18));
            g.FillPath(&dark, &bg);
            paintHeart(g, H, heartbeat(bpm, at));
            paintBpm(g, H, bpm);
            if (cfg.heartGraph)
                paintGraph(g, W, H, history, at);
            g.Flush(FlushIntentionSync);
        }
        blend(bgra, fw, b, m_panel.data(), 1.f);
    }

    Box Overlay::drawItem(uint8_t* bgra, int fw, int fh, int slot, Item const& it, DrawContext const& ctx) {
        static Stats const empty;
        Stats const& st = ctx.stats ? *ctx.stats : empty;
        auto& panel = m_panels[slot];
        if (!panel)
            panel = std::make_unique<Panel>();
        int const unit = std::clamp((int)(it.size * fh), 10, fh);
        Look const next = panel->look(it, unit, fw, ctx, st);
        if (panel->key != next.key || panel->px.empty())
            panel->paint(next, it, unit, fw, fh, st, ctx.at);
        Box b = place(it.x, it.y, panel->w, panel->h, fw, fh);
        blend(bgra, fw, b, panel->px.data(), it.opacity);
        return b;
    }
}
