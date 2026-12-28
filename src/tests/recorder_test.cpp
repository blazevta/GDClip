#include "../core/Overlay.hpp"
#include "../core/Recorder.hpp"
#include "sync.hpp"
#include <cstdio>
#include <filesystem>
#include <fstream>
using namespace gdclip;
namespace fs = std::filesystem;

static double corner(std::wstring const& path, double skip) {
    using Microsoft::WRL::ComPtr;
    DWORD const V = (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM;
    ComPtr<IMFSourceReader> r;
    ComPtr<IMFMediaType> t;
    if (FAILED(MFCreateSourceReaderFromURL(path.c_str(), nullptr, &r)))
        return -1;
    MFCreateMediaType(&t);
    t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    t->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
    r->SetCurrentMediaType(V, nullptr, t.Get());
    double worst = 0;
    for (;;) {
        DWORD flags = 0, len = 0;
        LONGLONG ts = 0;
        ComPtr<IMFSample> s;
        if (FAILED(r->ReadSample(V, 0, nullptr, &flags, &ts, &s)) || (flags & MF_SOURCE_READERF_ENDOFSTREAM))
            return worst;
        if (!s || ts < secs(skip + .1))
            continue;
        ComPtr<IMFMediaBuffer> b;
        BYTE* d;
        s->ConvertToContiguousBuffer(&b);
        b->Lock(&d, nullptr, &len);
        int want = d[(size_t)1060 * 1920 + 1800], n = 0;
        double sum = 0;
        for (int y = 860; y < 1070; y += 3)
            for (int x = 10; x < 420; x += 3, ++n)
                sum += std::abs(d[(size_t)y * 1920 + x] - want);
        worst = std::max(worst, sum / n);
        b->Unlock();
    }
}

int main(int, char** a) {
    ComScope com;
    MFStartup(MF_VERSION);
    std::wstring dir = widen(a[1]) + L"\\clips";
    fs::remove_all(dir);
    for (auto& d : Mic::list())
        printf("mic: %s\n", d.name.c_str());
    for (auto& d : Webcam::list())
        printf("webcam: %s\n", d.name.c_str());
    int bad = 0;
    auto check = [&](bool ok, char const* w) {
        if (!ok) {
            printf("  !! %s\n", w);
            ++bad;
        }
    };
    uint8_t m8[] = {0x00, 72}, m16[] = {0x01, 0x2c, 0x01};
    check(
        Heart::parseMeasurement(m8, 2) == 72 && Heart::parseMeasurement(m16, 3) == 300 &&
            Heart::parseText("HR: 143 bpm") == 143 && Heart::parseText("n/a") == 0,
        "heart rate parsing"
    );

    std::string hr = narrow(widen(a[1])) + "/hr.txt";
    std::ofstream(hr) << "128";
    Config c;
    c.heart = (int)HeartSource::File;
    c.heartFile = hr;
    c.filter = (int)FilterMode::Noise;
    c.deathMode = c.winMode = (int)LengthMode::Seconds;
    c.reaction = 3;
    c.separateTracks = true;
    c.intro = true;
    c.vertical = true;
    c.micVolume = 0;
    c.discord = true;
    c.raw = (int)RawMode::Wins;
    std::mutex mu;
    std::vector<ClipResult> done;
    {
        Recorder rec;
        rec.onSaved = [&](ClipResult r) {
            std::lock_guard l(mu);
            done.push_back(r);
        };
        rec.configure(c, dir, dir + L"\\thumbs", nullptr);
        rec.beginSession();
        rec.updateStats([](Stats& s) { s.card = {"Back On Track", "RobTop", "Easy", 1234, nullptr}; });
        Overlay ov;
        Image cam{640, 480};
        cam.bgra.resize(640 * 480 * 4);
        for (int y = 0; y < 480; ++y)
            for (int x = 0; x < 640; ++x) {
                auto* p = &cam.bgra[(y * 640 + x) * 4];
                p[0] = x / 3;
                p[1] = y / 2;
                p[2] = 120;
                p[3] = 255;
            }
        Ticks t0 = now(), audioAt = t0;
        int sent = 0;
        int startupDrops = -1;
        bool death = false, win = false, ended = false;
        float peak = 0;
        double hz = 0;
        auto on = [&](Ticks t) {
            return (t - t0) % secs(1) >= secs(.6);
        };
        while (now() - t0 < secs(14)) {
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
                if (auto f = rec.takeFrame(1920, 1080)) {
                    f->at = t;
                    auto* p = (uint32_t*)f->bgra.data();
                    int off = (int)((t - t0) / 40000) % 1920;
                    for (int y = 0; y < 1080; ++y)
                        for (int x = 0; x < 1920; ++x)
                            p[y * 1920 + x] =
                                0xff000000 | (x > off && x < off + 80 && y > 700 && y < 780 ? 0x40ff40
                                              : y > 780                                     ? 0x1040a0
                                                                                            : 0x2060e0);
                    if (on(t))
                        for (int y = 400; y < 680; ++y)
                            std::fill(p + y * 1920 + 700, p + y * 1920 + 1220, 0xffffffffu);
                    if (sent == 60) {
                        auto shot = f->bgra;
                        ov.drawWebcam(shot.data(), 1920, 1080, cam, c);
                        ov.drawHeart(
                            shot.data(), 1920, 1080, 128,
                            {{t - secs(20), 90}, {t - secs(10), 140}, {t - secs(5), 118}, {t, 128}}, t, c
                        );
                        savePng(dir + L"\\..\\overlay.png", shot.data(), 1920, 1080);
                    }
                    rec.submit(f);
                    ++sent;
                }
            if (startupDrops < 0 && t - t0 > secs(1))
                startupDrops = rec.droppedFrames();
            peak = std::max(peak, rec.mic.level());
            if (!death && t - t0 > secs(3)) {
                death = true;
                rec.clip({"Bloodbath 87%", t - secs(2), t + secs(1), t});
            }
            if (!win && t - t0 > secs(6)) {
                win = true;
                rec.clip({"Back On Track: 100%?", t - secs(5), t + secs(c.reaction), t, true});
            }
            if (win && !ended && t - t0 > secs(7)) {
                ended = true;
                rec.endSession();
            }
            Sleep(2);
        }
        printf(
            "sent %d frames, dropped %d (%d while starting), vertical dropped %d, %s, heart %d (%s), mic "
            "ok=%d peak=%.4f, "
            "active=%d\n",
            sent, rec.droppedFrames(), startupDrops, rec.droppedVertical(), rec.videoStatus().c_str(),
            rec.heart.bpm(), rec.heart.status().c_str(), rec.mic.ok(), peak, rec.active()
        );
        check(!rec.active(), "did not stop after the last clip");
        check(!rec.mic.running(), "mic left on after leaving the level");
        check(rec.droppedVertical() < 60, "vertical fell behind");
        check(rec.droppedFrames() == startupDrops && startupDrops < 40, "dropped frames");
    }
    check(done.size() == 2, "expected 2 clips");
    for (auto& r : done) {
        printf("%s %.2fs %s %s\n", r.ok ? "saved" : "FAILED", r.seconds, r.path.c_str(), r.error.c_str());
        check(r.ok && r.warning.empty(), "clip failed");
        fs::path wide(widen(r.path));
        std::ifstream f(wide, std::ios::binary);
        std::string bytes((std::istreambuf_iterator<char>(f)), {});
        for (std::string track : {"Everything", "Game", "Mic", "Discord"})
            check(
                bytes.find("soun" + std::string(12, 0) + track + std::string(1, 0)) != std::string::npos,
                track.c_str()
            );
        check(inSync(r.path, 1920, 1080, 1.9), "wide clip sync");
        check(
            inSync(narrow((wide.parent_path() / L"Vertical" / wide.filename()).wstring()), 1080, 1920, 1.9),
            "vertical clip sync"
        );
        fs::path raw = wide.parent_path() / L"Raw" / wide.filename();
        bool win = r.path.find("Back On") != std::string::npos;
        check(fs::exists(raw) == win, "raw footage only for wins");
        if (win) {
            check(inSync(narrow(raw.wstring()), 1920, 1080), "raw footage sync");
            printf(
                "  overlay in clip %.1f, in raw %.1f\n", corner(wide.wstring(), 1.9), corner(raw.wstring(), 0)
            );
            check(corner(wide.wstring(), 1.9) > 20, "clip has the card and heart rate");
            check(corner(raw.wstring(), 0) < 3, "raw footage has nothing on it");
        }
        if (!r.warning.empty())
            printf("  %s\n", r.warning.c_str());
    }
    if (done.size() == 2) {
        check(done[0].seconds > 4.7 && done[0].seconds < 6, "death clip length");
        check(done[1].seconds > 9.3 && done[1].seconds < 11, "win clip length");
    }
    printf(bad ? "FAILED %d\n" : "ALL OK\n", bad);
    return bad;
}
