#include "Intro.hpp"
#include "Gdi.hpp"

using namespace Gdiplus;

namespace gdclip {
    static float ease(double t, double from, double to) {
        float x = (float)std::clamp((t - from) / (to - from), 0.0, 1.0);
        return 1 - (1 - x) * (1 - x) * (1 - x);
    }

    static float pop(double t, double from, double to) {
        float x = (float)std::clamp((t - from) / (to - from), 0.0, 1.0) - 1;
        return 1 + 2.7f * x * x * x + 1.7f * x * x;
    }

    static void flamePath(GraphicsPath& p) {
        static PointF const pts[] = {{52, 2},  {56, 20}, {84, 32}, {86, 62}, {88, 84}, {71, 98}, {50, 98},
                                     {28, 98}, {12, 83}, {13, 61}, {14, 46}, {22, 40}, {27, 27}, {32, 33},
                                     {34, 38}, {36, 43}, {44, 33}, {52, 20}, {52, 2}};
        static PointF const play[] = {{39, 49}, {39, 83}, {68, 66}};
        p.AddBeziers(pts, (INT)std::size(pts));
        p.CloseFigure();
        p.AddPolygon(play, 3);
    }

    static void word(GraphicsPath& p, wchar_t const* s, float size, float x, float baseline) {
        FontFamily font(L"Bahnschrift"), fallback(L"Segoe UI");
        FontFamily& f = font.IsAvailable() ? font : fallback;
        float ascent = size * f.GetCellAscent(FontStyleBold) / f.GetEmHeight(FontStyleBold);
        p.AddString(
            s, -1, &f, FontStyleBold, size, PointF(x, baseline - ascent), StringFormat::GenericTypographic()
        );
    }

    void drawIntro(uint8_t* bgra, int w, int h, double t) {
        Bitmap bmp(w, h, w * 4, PixelFormat32bppRGB, bgra);
        Graphics g(&bmp);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
        g.Clear(Color(18, 14, 16));

        float s = std::min(h / 860.f, w / 1000.f) * (1 + .03f * (float)t);
        g.TranslateTransform(w / 2.f, h / 2.f);
        g.ScaleTransform(s, s);

        float open = ease(t, .38, .75);
        GraphicsPath top(FillModeWinding), name(FillModeWinding);
        word(top, L"clipped with", 54, 0, -56);
        word(name, L"GDClip", 150, 0, 72);
        RectF rs, rb;
        top.GetBounds(&rs);
        name.GetBounds(&rb);
        float const flame = 230, gap = 34, total = flame + gap + rb.Width;
        float flameX = -total / 2 * open;
        flameX += flame / 2 * open;

        if (open > 0) {
            auto state = g.Save();
            float left = flameX + flame / 2 + gap;
            g.SetClip(RectF(left - 6, -300, 2000, 600));
            float slide = -(1 - open) * rb.Width;
            SolidBrush cream(Color(255, 236, 214)), white(Color(255, 255, 255));
            Matrix a(1, 0, 0, 1, left - rs.X + slide * .7f + 4, 0), b(1, 0, 0, 1, left - rb.X + slide, 0);
            top.Transform(&a);
            name.Transform(&b);
            g.FillPath(&cream, &top);
            g.FillPath(&white, &name);
            g.Restore(state);
        }

        float size = pop(t, 0, .34);
        if (size > .01f) {
            GraphicsPath p(FillModeAlternate);
            flamePath(p);
            float wobble = .02f * (float)std::sin(t * 13);
            Matrix m(1, 0, 0, 1, flameX, flame / 2);
            m.Scale(flame / 100 * size * (1 - wobble), flame / 100 * size * (1 + wobble));
            m.Translate(-50, -100);
            p.Transform(&m);
            RectF r;
            p.GetBounds(&r);
            r.Inflate(2, 2);
            LinearGradientBrush fire(r, Color(255, 122, 38), Color(255, 74, 48), LinearGradientModeVertical);
            g.FillPath(&fire, &p);
        }

        if (float out = ease(t, kIntroSeconds - .22, kIntroSeconds); out > 0) {
            g.ResetTransform();
            SolidBrush black(Color((BYTE)(out * 255), 0, 0, 0));
            g.FillRectangle(&black, 0, 0, w, h);
        }
    }

    std::vector<PacketPtr>
    makeIntro(VideoFormat const& fmt, std::vector<uint8_t> const& header, std::string& error) {
        GdiSession gdi;
        int frames = (int)(kIntroSeconds * fmt.fps);
        std::vector<uint8_t> px((size_t)fmt.width * fmt.height * 4), nv12(px.size() * 3 / 8);
        std::vector<PacketPtr> out;
        for (bool gpu : {true, false}) {
            H264Encoder enc;
            out.clear();
            if (!enc.open(fmt, error, gpu))
                continue;
            error = "the encoder settings didn't match";
            bool ok = true;
            for (int i = 0; ok && i < frames; ++i) {
                drawIntro(px.data(), fmt.width, fmt.height, (double)i / fmt.fps);
                bgraToNv12(px.data(), fmt.width, fmt.height, nv12.data());
                ok = enc.encode(nv12.data(), i * (kSecond / fmt.fps), out) &&
                     (enc.header().empty() || enc.header() == header);
            }
            if (ok)
                enc.drain(out);
            if (ok && enc.header() == header && (int)out.size() == frames && out[0]->key) {
                error.clear();
                break;
            }
            out.clear();
        }
        return out;
    }
}
