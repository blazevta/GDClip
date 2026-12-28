#pragma once
#include "Common.hpp"
#include <objidl.h>

namespace Gdiplus {
    using std::max;
    using std::min;
}

#include <gdiplus.h>

namespace gdclip {
    class GdiSession {
    public:
        GdiSession() {
            Gdiplus::GdiplusStartupInput in;
            Gdiplus::GdiplusStartup(&m_token, &in, nullptr);
        }

        ~GdiSession() {
            Gdiplus::GdiplusShutdown(m_token);
        }

        GdiSession(GdiSession const&) = delete;
        GdiSession& operator=(GdiSession const&) = delete;

    private:
        ULONG_PTR m_token = 0;
    };

    inline void roundRect(Gdiplus::GraphicsPath& p, float x, float y, float w, float h, float r) {
        r = std::max(.5f, std::min({r, w / 2, h / 2}));
        p.AddArc(x, y, r * 2, r * 2, 180, 90);
        p.AddArc(x + w - r * 2, y, r * 2, r * 2, 270, 90);
        p.AddArc(x + w - r * 2, y + h - r * 2, r * 2, r * 2, 0, 90);
        p.AddArc(x, y + h - r * 2, r * 2, r * 2, 90, 90);
        p.CloseFigure();
    }
}
