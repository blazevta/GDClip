#include "../core/Rings.hpp"
#include <cstdio>
using namespace gdclip;

static double drift(double ppm, int minutes) {
    AudioRing ring;
    ring.reset(44100, 1, 20);
    Ticks const start = secs(1000);
    int const block = 1024;
    std::vector<float> buf(block);
    int64_t sent = 0, blocks = (int64_t)minutes * 60 * 44100 / block;
    double worst = 0;
    uint32_t seed = 1;
    for (int64_t b = 0; b < blocks; ++b) {
        double t = sent / 44100. * (1 + ppm / 1e6);
        for (int i = 0; i < block; ++i) {
            double at = (sent + i) / 44100. * (1 + ppm / 1e6);
            buf[i] = std::fmod(at, 1.0) < .01 ? .9f : 0.f;
        }
        seed = seed * 1664525 + 1013904223;
        double jitter = (seed >> 16) % 1000 / 1000. * .02;
        ring.write(start + secs(t + jitter), buf.data(), block, 1);
        sent += block;
        if (b % 200 == 199) {
            double second = std::floor(t) - 2;
            auto got = ring.read(start + secs(second - .2), 44100 * 4 / 10);
            for (size_t i = 0; i < got.size(); ++i)
                if (got[i] > .5f) {
                    worst = std::max(worst, std::abs(i / 44100. - .2));
                    break;
                }
        }
    }
    return worst * 1000;
}

int main() {
    int bad = 0;
    auto check = [&](bool ok, char const* w) {
        printf("  %s %s\n", ok ? "ok" : "!!", w);
        bad += !ok;
    };
    for (double ppm : {0., 100., -100.}) {
        double ms = drift(ppm, 60);
        printf("  %+.0f ppm for an hour: up to %.0f ms off\n", ppm, ms);
        check(ms < 35, "stays in sync");
    }
    AudioRing gap;
    gap.reset(48000, 1, 5);
    std::vector<float> loud(480, .5f);
    Ticks at = secs(100);
    for (int i = 0; i < 100; ++i, at += secs(.01))
        gap.write(at, loud.data(), 480, 1, true);
    at += secs(.05);
    for (int i = 0; i < 20; ++i, at += secs(.01))
        gap.write(at, loud.data(), 480, 1, true);
    auto got = gap.read(secs(101), 12000);
    check(
        got[2300] == 0 && got[2500] > .4f && got[11900] > .4f, "a short pause doesn't move what comes after"
    );
    gap.grow(20);
    check(gap.read(secs(101), 12000) == got, "making room keeps the sound");

    printf(bad ? "FAILED %d\n" : "ALL OK\n", bad);
    return bad;
}
