#include "../core/Recorder.hpp"
#include "sync.hpp"
#include <cstdio>
#include <filesystem>
namespace fs = std::filesystem;

int main(int, char** a) {
    ComScope com;
    MFStartup(MF_VERSION);
    std::wstring dir = widen(a[1]) + L"\\session";
    fs::remove_all(dir);
    int bad = 0;
    auto check = [&](bool ok, char const* w) {
        printf("  %s %s\n", ok ? "ok" : "!!", w);
        bad += !ok;
    };
    Config c;
    c.enabled = false;
    c.mic = false;
    c.fps = 30;
    c.deathMode = c.winMode = (int)LengthMode::Seconds;
    c.deathSeconds = c.afterDeath = c.winSeconds = c.reaction = 2;
    std::mutex mu;
    std::vector<ClipResult> done;
    Recorder rec;
    rec.onSaved = [&](ClipResult r) {
        std::lock_guard l(mu);
        done.push_back(r);
    };
    auto set = [&] {
        rec.configure(c, dir, dir + L"\\thumbs", nullptr);
    };
    set();
    rec.beginSession();
    Ticks t0 = now(), audioAt = t0;
    double hz = 0;
    auto on = [&](Ticks t) {
        return (t - t0) % secs(1) >= secs(.6);
    };
    auto play = [&](double until) {
        while (now() - t0 < secs(until)) {
            Ticks t = now();
            while (audioAt < t) {
                float buf[1024 * 2];
                for (int i = 0; i < 1024; ++i)
                    buf[i * 2] = buf[i * 2 + 1] = on(audioAt + i * kSecond / 44100)
                                                      ? .3f * (float)sin(hz += 6.2831853 * 440 / 44100)
                                                      : 0.f;
                rec.gameAudio(audioAt, buf, 1024, 2, 44100);
                audioAt += 1024 * kSecond / 44100;
            }
            if (rec.wantsFrame(t))
                if (auto f = rec.takeFrame(640, 360)) {
                    f->at = t;
                    std::fill(f->bgra.begin(), f->bgra.end(), (uint8_t)(on(t) ? 255 : 40));
                    rec.submit(f);
                }
            Sleep(2);
        }
    };
    play(.5);
    check(!rec.active(), "off means off");
    c.enabled = true;
    set();
    play(4.5);
    check(rec.active(), "turning it on in a level starts recording");
    c.winSeconds = 60;
    set();
    play(6.5);
    Ticks t = now();
    rec.clip({"longer", t - secs(5), t, t});
    play(7);
    c.enabled = false;
    set();
    rec.clip({"while off", t - secs(2), now(), now()});
    play(8);
    check(!rec.active(), "turning it off in a level stops recording");
    c.enabled = true;
    set();
    play(10.5);
    t = now();
    rec.clip({"closing", t - secs(1.5), t + secs(20), t});
    play(11.5);
    check(rec.pendingClips() == 1, "still waiting for the reaction");
    Ticks from = now();
    rec.flush(30);
    printf("  closing took %.2fs\n", (double)(now() - from) / kSecond);
    check(rec.pendingClips() == 0, "nothing left to save");
    std::lock_guard l(mu);
    check(done.size() == 2, "2 clips, none while it was off");
    for (auto& r : done) {
        printf("%s %.2fs %s %s\n", r.ok ? "saved" : "FAILED", r.seconds, r.path.c_str(), r.error.c_str());
        check(r.ok && inSync(r.path, 640, 360), "has all its sound, in sync");
    }
    if (done.size() == 2) {
        check(done[0].seconds > 4.8, "changing the length kept what was there");
        check(done[1].seconds > 2 && done[1].seconds < 4, "closing the game keeps the clip");
    }
    printf(bad ? "FAILED %d\n" : "ALL OK\n", bad);
    return bad;
}
