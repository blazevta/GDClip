#include "Vertical.hpp"
#include "Sampling.hpp"

namespace gdclip {
    Box gameBox(Config const& cfg, int w, int h) {
        int gh = std::clamp((int)(w * 9 / 16.f * cfg.vZoom), 16, h) & ~1;
        int y = std::clamp((int)(cfg.vGameY * h - gh / 2.f), 0, h - gh);
        return {0, y, w, gh};
    }

    Config verticalConfig(Config const& cfg) {
        Config v = cfg;
        v.cam = cfg.cam && cfg.vCam;
        v.camX = cfg.vCamX;
        v.camY = cfg.vCamY;
        v.camSize = cfg.vCamSize;
        v.camShape = cfg.vCamShape;
        if (!cfg.vHeart)
            v.heart = (int)HeartSource::Off;
        v.heartX = cfg.vHeartX;
        v.heartY = cfg.vHeartY;
        v.heartSize = cfg.vHeartSize;
        Box game = gameBox(cfg, 1080, 1920);
        for (auto& i : v.items) {
            i.on = i.on && i.vOn;
            i.x = i.vx < 0 ? i.x : i.vx;
            float edge = std::min(i.size / 2 + .02f, .5f), y = std::clamp(i.y, edge, 1 - edge);
            i.y = i.vy < 0 ? (game.y + y * game.h) / 1920.f : i.vy;
            i.size = i.vsize > 0 ? i.vsize : i.size * game.h / 1920.f;
        }
        return v;
    }

    void resize(
        uint8_t const* src, int srcW, int srcH, float x0, float y0, float cropW, float cropH, uint8_t* dst,
        int dstW, Box b
    ) {
        Columns cols(b.w);
        for (int x = 0; x < b.w; ++x)
            cols.set(x, std::clamp(x0 + (x + .5f) * cropW / b.w - .5f, 0.f, srcW - 1.001f));
        splitRows(b.h, [&](int first, int last) {
            for (int y = first; y < last; ++y) {
                Rows rows(src, srcW, std::clamp(y0 + (y + .5f) * cropH / b.h - .5f, 0.f, srcH - 1.001f));
                uint8_t* out = dst + ((size_t)(b.y + y) * dstW + b.x) * 4;
                for (int x = 0; x < b.w; ++x, out += 4)
                    rows.sample(cols, x, out);
            }
        });
    }

    static void
    blurredBackground(uint8_t* out, int w, int h, uint8_t const* game, int gw, int gh, Box hole, int top) {
        constexpr int W = 27, H = 48;
        static thread_local std::vector<uint8_t> tiny, tmp;
        tiny.assign(W * H * 4, 255);
        float cropW = std::min((float)gw, gh * 9 / 16.f), x0 = (gw - cropW) / 2;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                int sum[3]{};
                for (int j = 0; j < 6; ++j)
                    for (int i = 0; i < 6; ++i) {
                        int px = std::min((int)(x0 + (x + (i + .5f) / 6) * cropW / W), gw - 1);
                        int py = std::min((int)((y + (j + .5f) / 6) * gh / H), gh - 1);
                        for (int k = 0; k < 3; ++k)
                            sum[k] += game[((size_t)py * gw + px) * 4 + k];
                    }
                for (int k = 0; k < 3; ++k)
                    tiny[(y * W + x) * 4 + k] = (uint8_t)(sum[k] * 45 / 3600);
            }
        for (int pass = 0; pass < 3; ++pass) {
            tmp = tiny;
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x)
                    for (int k = 0; k < 3; ++k) {
                        int sum = 0;
                        for (int j = -1; j <= 1; ++j)
                            for (int i = -1; i <= 1; ++i)
                                sum +=
                                    tmp[(std::clamp(y + j, 0, H - 1) * W + std::clamp(x + i, 0, W - 1)) * 4 +
                                        k];
                        tiny[(y * W + x) * 4 + k] = (uint8_t)(sum / 9);
                    }
        }
        static thread_local std::vector<uint8_t> half;
        half.resize((size_t)w * (h / 2) * 4);
        auto fill = [&](int from, int to) {
            int a = from / 2, b = std::min((to + 1) / 2, h / 2);
            if (to <= from || b <= a)
                return;
            resize(
                tiny.data(), W, H, 0, (float)a * H / (h / 2), W, (float)(b - a) * H / (h / 2), half.data(), w,
                {0, a, w, b - a}
            );
            for (int y = from; y < to; ++y)
                memcpy(
                    out + (size_t)y * w * 4, &half[(size_t)std::min(y / 2, h / 2 - 1) * w * 4], (size_t)w * 4
                );
        };
        fill(top, hole.y);
        fill(hole.y + hole.h, h);
    }

    void drawVertical(
        uint8_t* out, int w, int h, uint8_t const* game, int gw, int gh, Config const& cfg, int covered
    ) {
        Box b = gameBox(cfg, w, h);
        if (cfg.vBlur)
            blurredBackground(out, w, h, game, gw, gh, b, covered);
        else {
            auto* px = (uint32_t*)out;
            std::fill(px, px + (size_t)b.y * w, 0xff000000u);
            std::fill(px + (size_t)(b.y + b.h) * w, px + (size_t)h * w, 0xff000000u);
        }
        float cropW = std::min((float)gw, (float)gh * b.w / b.h),
              cropH = std::min((float)gh, (float)gw * b.h / b.w);
        resize(game, gw, gh, (gw - cropW) * cfg.vFocus, (gh - cropH) / 2, cropW, cropH, out, w, b);
    }
}
