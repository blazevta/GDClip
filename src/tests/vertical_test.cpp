#include "../core/Encoder.hpp"
#include "../core/Vertical.hpp"
#include <cstdio>
using namespace gdclip;

int main(int argc, char** a) {
    ComScope com;
    int bad = 0;
    auto check = [&](bool ok, char const* w) {
        printf("  %s %s\n", ok ? "ok" : "!!", w);
        bad += !ok;
    };
    std::wstring dir = widen(a[1]);
    int const gw = 1920, gh = 1080, w = 1080, h = 1920;
    std::vector<uint8_t> game(gw * gh * 4), out(w * h * 4);
    for (int y = 0; y < gh; ++y)
        for (int x = 0; x < gw; ++x) {
            uint32_t c = y > 780 ? 0xff1a3c9c : (x / 120 + y / 120) % 2 ? 0xff2a63e8 : 0xff2558d0;
            if (x > 560 && x < 660 && y > 680 && y < 780)
                c = 0xffff7a26;
            if (x > 1100 && x < 1300 && y > 660 && y < 780)
                c = 0xff101018;
            ((uint32_t*)game.data())[y * gw + x] = c;
        }
    Image cam{1280, 720};
    cam.bgra.resize(1280 * 720 * 4);
    for (int y = 0; y < 720; ++y)
        for (int x = 0; x < 1280; ++x) {
            uint32_t c = 0xff000000 | (90 + x / 16) << 16 | (80 + y / 10) << 8 | 100;
            int dx = x - 640, dy = y - 330;
            if (dx * dx + dy * dy < 170 * 170)
                c = 0xffe8b89a;
            ((uint32_t*)cam.bgra.data())[y * 1280 + x] = c;
        }
    Config c;
    c.vertical = c.cam = true;
    c.heart = (int)HeartSource::Bluetooth;
    c.camBorder = false;
    Item attempt;
    attempt.content = "Attempt {attempt}";
    attempt.x = attempt.y = 0;
    Item bar;
    bar.type = (int)ItemType::Progress;
    bar.x = .5f;
    bar.y = 0;
    bar.size = .035f;
    bar.color = 1;
    Item moved = attempt;
    moved.content = "GG";
    moved.vx = .5f;
    moved.vy = .95f;
    moved.vsize = .05f;
    Item off = attempt;
    off.content = "HIDDEN";
    off.vOn = false;
    c.items = {attempt, bar, moved, off};
    Config v = verticalConfig(c);
    check(v.items.back().on == false && v.items.size() == 4, "overlay hidden in vertical");
    Box g = gameBox(c, w, h), camBox = webcamBox(v, w, h, 16 / 9.f), heart = heartBox(v, w, h);
    printf(
        "  game %d..%d  webcam %d..%d  heart %d..%d\n", g.y, g.y + g.h, camBox.y, camBox.y + camBox.h,
        heart.y, heart.y + heart.h
    );
    check(
        camBox.y == 0 && camBox.w == w && std::abs(camBox.h - g.y) < 6, "webcam sits right on top of the game"
    );
    check(heart.y > g.y + g.h, "heart rate is under the game");

    Overlay ov;
    Ticks at = now();
    Stats st;
    st.attempt = 1337;
    st.percent = 62;
    st.best = 71;
    st.attemptStart = at - secs(60);
    st.wonAt = at - secs(1);
    std::vector<Heart::Sample> hist;
    for (int i = 30; i >= 0; --i)
        hist.push_back({at - secs(i), 120 + (30 - i) + (int)(6 * sin(i * .8))});
    auto frame = [&](Ticks t) {
        DrawContext ctx{t, 152, 0, &st, nullptr, 164};
        drawVertical(out.data(), w, h, game.data(), gw, gh, c, camBox.h);
        ov.drawWebcam(out.data(), w, h, cam, v);
        ov.drawHeart(out.data(), w, h, 152, hist, t, v);
        ov.drawPeak(out.data(), w, h, v, ctx);
        int slot = 0;
        for (auto& i : v.items) {
            if (i.on)
                ov.drawItem(out.data(), w, h, slot, i, ctx);
            ++slot;
        }
    };
    frame(at);
    savePng(dir + L"\\vertical.png", out.data(), w, h);
    auto timed = [&](char const* what, auto fn) {
        Ticks t = now();
        for (int i = 0; i < 60; ++i)
            fn(at + i * kSecond / 60);
        printf("    %s %.2f ms\n", what, (now() - t) / 1e4 / 60);
    };
    timed("game and blur", [&](Ticks) { drawVertical(out.data(), w, h, game.data(), gw, gh, c, camBox.h); });
    timed("webcam", [&](Ticks) { ov.drawWebcam(out.data(), w, h, cam, v); });
    timed("heart", [&](Ticks t) { ov.drawHeart(out.data(), w, h, 152, hist, t, v); });
    std::vector<uint8_t> nv(w * h * 3 / 2);
    Ticks t0 = now();
    int const n = 200;
    for (int i = 0; i < n; ++i) {
        frame(at + i * kSecond / 60);
        bgraToNv12(out.data(), w, h, nv.data());
    }
    double ms = (now() - t0) / 1e4 / n;
    printf("  %.2f ms a frame\n", ms);
    check(ms < 11, "fast enough for 60 fps");
    printf(bad ? "FAILED %d\n" : "ALL OK\n", bad);
    return bad;
}
