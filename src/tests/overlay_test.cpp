#define NOMINMAX
#include <winsock2.h>
#include <windows.h>
#include "../core/Encoder.hpp"
#include "../core/Overlay.hpp"
#include <cstdio>
using namespace gdclip;

int main(int, char** a) {
    ComScope com;
    int bad = 0;
    auto check = [&](bool ok, char const* w) {
        if (!ok) {
            printf("  !! %s\n", w);
            ++bad;
        }
    };
    check(
        Heart::parseLink("142") == 142 && Heart::parseLink("{\"ts\":120,\"heartRate\":151}") == 151 &&
            Heart::parseLink("{\"id\":99,\"data\":{\"heart_rate\": 88}}") == 88 &&
            Heart::parseLink("{\"id\":99}") == 0,
        "link parsing"
    );
    uint8_t osc[] = "/avatar/parameters/HR\0\0\0,i\0\0\0\0\0\x89",
            pct[] = "/avatar/parameters/HRPercent\0\0\0\0,f\0\0\x3f\0\0\0";
    check(Heart::parseOsc(osc, sizeof osc - 1) == 137, "osc int");
    check(Heart::parseOsc(pct, sizeof pct - 1) == 0, "osc percent ignored");
    for (size_t n = 0; n < sizeof osc; ++n)
        Heart::parseOsc(osc, n);
    {
        Heart h;
        Heart::Options o;
        o.source = HeartSource::Osc;
        o.port = 19057;
        h.start(o);
        Sleep(400);
        WSADATA w;
        WSAStartup(MAKEWORD(2, 2), &w);
        SOCKET s = socket(AF_INET, SOCK_DGRAM, 0);
        sockaddr_in to{};
        to.sin_family = AF_INET;
        to.sin_port = htons(19057);
        to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        sendto(s, (char*)osc, sizeof osc - 1, 0, (sockaddr*)&to, sizeof to);
        Sleep(200);
        printf("osc: %d bpm (%s)\n", h.bpm(), h.status().c_str());
        check(h.bpm() == 137, "osc over udp");
    }
    Stats st;
    st.level = "Bloodbath";
    st.creator = "Riot";
    st.attempt = 4821;
    st.best = 87;
    st.percent = 64.4f;
    st.clicks = 312;
    st.held[0] = true;
    Ticks at = now();
    st.attemptStart = at - secs(75.3);
    st.sessionStart = at - secs(4000);
    for (int i = 0; i < 9; ++i)
        st.presses.push_back(at - secs(.1 * i));
    st.presses.push_front(at - secs(3));
    std::sort(st.presses.begin(), st.presses.end());
    DrawContext ctx{at, 128, .5f, &st, nullptr};
    auto t = fillTokens(
        "{level} by {creator} #{attempt} {percent}/{best} {run} {session} {cps} {bpm} {nope} {", ctx
    );
    printf("%s\n", t.c_str());
    check(t == "Bloodbath by Riot #4821 64/87 1:15.3 1:06:40 9 128 {nope} {", "tokens");
    int W = 1280, H = 720;
    std::vector<uint8_t> f(W * H * 4);
    for (int i = 0; i < W * H; ++i) {
        f[i * 4] = 150;
        f[i * 4 + 1] = 70;
        f[i * 4 + 2] = 60 + (i % W) / 12;
        f[i * 4 + 3] = 255;
    }
    Overlay ov;
    auto item = [&](ItemType ty, char const* c, float x, float y, float s, int col, int font = 0,
                    bool bg = true) {
        Item i;
        i.type = (int)ty;
        i.content = c;
        i.x = x;
        i.y = y;
        i.size = s;
        i.color = col;
        i.font = font;
        i.background = bg;
        return i;
    };
    std::vector<Item> items{
        item(ItemType::Text, "Attempt {attempt}", 0, 0, .08f, 0),
        item(ItemType::Text, "{percent}%", .5f, .1f, .16f, 1, 1, false),
        item(ItemType::Text, "{level}\\nby {creator}", 1, 0, .07f, 3, 2),
        item(ItemType::Progress, "", .5f, .95f, .035f, 1),
        item(ItemType::Clicks, "", 0, .5f, .14f, 5),
        item(ItemType::Voice, "", 1, .5f, .13f, 4),
        item(ItemType::Browser, "", .5f, .5f, .3f, 0),
        item(ItemType::Image, a[2], 1, 1, .22f, 0),
        item(ItemType::Text, "comic {run}", 0, 1, .07f, 6, 4, false)
    };
    Ticks t0 = now();
    int n = 60;
    for (int k = 0; k < n; ++k) {
        ctx.at = at + k * secs(1. / 60);
        auto c = f;
        int s = 0;
        for (auto& i : items) {
            Box b = ov.drawItem(c.data(), W, H, s++, i, ctx);
            check(b.x >= 0 && b.y >= 0 && b.x + b.w <= W && b.y + b.h <= H, "out of frame");
        }
        if (k == n - 1)
            savePng(widen(a[1]) + L"\\items.png", c.data(), W, H);
    }
    printf("all 9 overlays: %.2f ms a frame\n", (now() - t0) / 1e4 / n);
    printf(bad ? "FAILED %d\n" : "ALL OK\n", bad);
    return bad;
}
