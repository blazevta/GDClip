#include "../core/VoiceFilter.hpp"
#include <cstdio>
#include <fstream>
#include <random>
#include <thread>
using namespace gdclip;
using V = std::vector<float>;

static V wav(std::string const& p) {
    std::ifstream f(p, std::ios::binary);
    std::vector<char> d((std::istreambuf_iterator<char>(f)), {});
    size_t i = 12;
    while (i + 8 < d.size() && memcmp(&d[i], "data", 4))
        i += 8 + *(uint32_t*)&d[i + 4];
    V o;
    for (i += 8; i + 1 < d.size(); i += 2)
        o.push_back(*(int16_t*)&d[i] / 32768.f);
    return o;
}

static void save(std::string const& p, V const& x) {
    std::ofstream f(p, std::ios::binary);
    auto u = [&](uint32_t v, int n) {
        f.write((char*)&v, n);
    };
    uint32_t n = (uint32_t)x.size() * 2;
    f << "RIFF";
    u(36 + n, 4);
    f << "WAVEfmt ";
    u(16, 4);
    u(1, 2);
    u(1, 2);
    u(48000, 4);
    u(96000, 4);
    u(2, 2);
    u(16, 2);
    f << "data";
    u(n, 4);
    for (float v : x)
        u((uint16_t)(int16_t)(std::clamp(v, -1.f, 1.f) * 32767), 2);
}

static float db(V const& x, size_t a = 0, size_t b = SIZE_MAX) {
    double e = 1e-12;
    b = std::min(b, x.size());
    for (size_t i = a; i < b; ++i)
        e += x[i] * x[i];
    return (float)(10 * log10(e / std::max<size_t>(b - a, 1)));
}

static V scale(V x, float d) {
    float g = powf(10, d / 20);
    for (auto& v : x)
        v *= g;
    return x;
}

static V add(V a, V const& b, size_t at = 0) {
    for (size_t i = 0; i < b.size() && at + i < a.size(); ++i)
        a[at + i] += b[i];
    return a;
}

static V music(size_t n, float seed) {
    V o(n);
    float notes[] = {220, 277, 330, 440, 370, 294};
    for (size_t i = 0; i < n; ++i) {
        float t = i / 48000.f, f = notes[(int)(t * 2 + seed) % 6];
        for (int h = 1; h < 6; ++h)
            o[i] += .05f / h * sinf(6.2831853f * f * h * t);
    }
    return o;
}

static V hiss(size_t n, unsigned s) {
    std::mt19937 r(s);
    std::normal_distribution<float> g(0, .0008f);
    V o(n);
    for (auto& v : o)
        v = g(r);
    return o;
}

int main(int, char** a) {
    std::string d = std::string(a[1]) + "/";
    V me = wav(d + "me_train.wav"), meT = wav(d + "me_test.wav"), tv = wav(d + "tv_train.wav"),
      tvT = wav(d + "tv_test.wav");
    printf("voice %.1fs room %.1fs\n", me.size() / 48e3, tv.size() / 48e3);
    std::atomic<int> bad{0};
    std::mutex io;

    struct Case {
        bool room;
        float tv;
        float minCut, minGain;
    };

    std::vector<Case> cases{{true, -12, 20, 3}, {true, -5, 14, 2}, {false, -20, 14, 0}, {false, -12, 9, 0}};
    auto run = [&](Case c) {
        std::string log;
        char line[400];
        auto check = [&](bool ok, char const* what) {
            if (!ok) {
                log += std::string("  !! ") + what + "\n";
                ++bad;
            }
        };
        float mus = c.tv + 2;
        V enrol = add(me, hiss(me.size(), 1));
        V room = add(add(scale(tv, c.tv), scale(music(tv.size(), 0), mus)), hiss(tv.size(), 2));
        VoiceModel model;
        std::atomic<float> prog{0};
        std::string err;
        Ticks t0 = now();
        if (!model.train(enrol, c.room ? room : V{}, prog, err)) {
            printf("train failed: %s\n", err.c_str());
            ++bad;
            return;
        }
        double trainS = (now() - t0) / 1e7;
        Config cfg;
        cfg.keepClicks = false;
        cfg.boostClicks = false;
        V bg = add(add(scale(tvT, c.tv), scale(music(tvT.size(), 3), mus)), hiss(tvT.size(), 3));
        V outBg = filterVoice(bg, 0, {}, cfg, model);
        V solo = add(meT, hiss(meT.size(), 4)), outMe = filterVoice(solo, 0, {}, cfg, model);
        V ref = meT;
        highpass(ref, 90);
        V soloRef = solo;
        highpass(soloRef, 90);
        V bgLong(meT.size());
        for (size_t i = 0; i < bgLong.size(); ++i)
            bgLong[i] = bg[i % bg.size()];
        V both = add(meT, bgLong), outBoth = filterVoice(both, 0, {}, cfg, model);
        V e = outBoth;
        for (size_t i = 0; i < e.size(); ++i)
            e[i] -= ref[i];
        V bgRef = bg;
        highpass(bgRef, 90);
        V bl = bgLong;
        highpass(bl, 90);
        int talk = 0, lost = 0, bgFrames = 0, bgOpen = 0;
        for (size_t i = 0; i + 2400 < ref.size(); i += 2400)
            if (db(ref, i, i + 2400) > -38) {
                ++talk;
                if (db(outBoth, i, i + 2400) < db(ref, i, i + 2400) - 10)
                    ++lost;
            }
        for (size_t i = 0; i + 2400 < bg.size(); i += 2400) {
            ++bgFrames;
            if (db(outBg, i, i + 2400) > db(bgRef, i, i + 2400) - 12)
                ++bgOpen;
        }
        float cut = db(bgRef) - db(outBg), loss = db(soloRef) - db(outMe), in = db(ref) - db(bl),
              out = db(ref) - db(e);
        snprintf(
            line, sizeof line,
            "%-10s tv %+.0fdB: train %.1fs | background cut %.1f dB (leaks %d%%) | my voice lost %.1f dB, "
            "dropped %d%% | SNR %.1f -> %.1f\n",
            c.room ? "with room" : "voice only", c.tv, trainS, cut, 100 * bgOpen / bgFrames, loss,
            100 * lost / talk, in, out
        );
        log += line;
        check(cut > c.minCut, "background not muted enough");
        check(loss < 1.5f && lost * 100 < talk * 6, "my voice got muted");
        check(out > in + c.minGain || out > 14, "mixed speech not improved");
        if (c.room && c.tv < -10) {
            cfg.keepClicks = true;
            std::vector<Ticks> clicks;
            V x = bg;
            V only(bg.size());
            std::mt19937 r(9);
            std::normal_distribution<float> g;
            for (size_t at = 24000; at + 4000 < x.size(); at += 19200) {
                clicks.push_back((Ticks)(at * kSecond / 48000));
                for (int i = 0; i < 1400; ++i) {
                    float s = .25f * g(r) * expf(-i / 180.f);
                    x[at + 576 + i] += s;
                    only[at + 576 + i] += s;
                }
            }
            V y = filterVoice(x, 0, clicks, cfg, model);
            cfg.keepClicks = false;
            V yn = filterVoice(x, 0, {}, cfg, model);
            float ci = 0, kept = 0, un = 0;
            int n = 0;
            for (size_t at = 24000; at + 4000 < x.size(); at += 19200, ++n) {
                ci += db(only, at + 576, at + 1500);
                kept += db(y, at + 576, at + 1500);
                un += db(yn, at + 576, at + 1500);
            }
            snprintf(
                line, sizeof line, "  clicks: %.1f dB in, %.1f dB out with keep-clicks, %.1f dB without\n",
                ci / n, kept / n, un / n
            );
            log += line;
            check(fabs(ci / n - kept / n) < 1.5f, "clicks changed");
            for (int mode : {(int)FilterMode::MyVoice, (int)FilterMode::Off}) {
                Config b;
                b.filter = mode;
                b.boostClicks = false;
                V flat = filterVoice(x, 0, clicks, b, model);
                b.boostClicks = true;
                V loud = filterVoice(x, 0, clicks, b, model);
                float up = 0, away = 0;
                int k = 0;
                for (size_t at = 24000; at + 19200 < x.size(); at += 19200, ++k) {
                    up += db(loud, at + 576, at + 1200) - db(flat, at + 576, at + 1200);
                    for (size_t i = at + 6000; i < at + 14000; ++i)
                        away = std::max(away, std::abs(loud[i] - flat[i]));
                }
                V quiet = hiss(x.size(), 12);
                V q0, q1;
                b.boostClicks = false;
                q0 = filterVoice(quiet, 0, clicks, b, model);
                b.boostClicks = true;
                q1 = filterVoice(quiet, 0, clicks, b, model);
                snprintf(
                    line, sizeof line,
                    "  boost (%s): clicks %+.1f dB, change elsewhere %.5f, silent presses touched: %s\n",
                    mode ? "filter" : "off", up / k, away, q0 == q1 ? "no" : "yes"
                );
                log += line;
                check(up / k > 2 && up / k < 4.5f && away == 0, "click boost");
                check(q0 == q1, "boosted something that isn't a click");
            }
            save(d + "in_mix.wav", both);
            save(d + "out_mix.wav", outBoth);
            save(d + "out_clicks.wav", y);
            std::wstring mp = widen(d + "model.bin");
            VoiceModel m2;
            check(
                model.save(mp) && m2.load(mp) && filterVoice(both, 0, {}, cfg, m2) == outBoth,
                "save/load mismatch"
            );
        }
        for (float st : {.8f, .9f, 1.f}) {
            Config k;
            k.keepClicks = false;
            k.strictness = st;
            V b2 = filterVoice(bg, 0, {}, k, model), m2 = filterVoice(both, 0, {}, k, model);
            int f = 0, open = 0, t2 = 0, gone = 0;
            for (size_t i = 0; i + 2400 < bg.size(); i += 2400) {
                ++f;
                if (db(b2, i, i + 2400) > db(bgRef, i, i + 2400) - 12)
                    ++open;
            }
            for (size_t i = 0; i + 2400 < ref.size(); i += 2400)
                if (db(ref, i, i + 2400) > -38) {
                    ++t2;
                    if (db(m2, i, i + 2400) < db(ref, i, i + 2400) - 10)
                        ++gone;
                }
            snprintf(
                line, sizeof line,
                "  strictness %3.0f%%: background cut %.1f dB (leaks %d%%), my words dropped %d%%\n",
                st * 100, db(bgRef) - db(b2), 100 * open / f, 100 * gone / t2
            );
            log += line;
        }
        std::lock_guard l(io);
        fputs(log.c_str(), stdout);
    };
    std::vector<std::thread> th;
    for (auto c : cases)
        th.emplace_back(run, c);
    for (auto& t : th)
        t.join();
    printf(bad ? "FAILED %d\n" : "ALL OK\n", (int)bad);
    return bad;
}
