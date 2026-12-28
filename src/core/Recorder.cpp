#include "Recorder.hpp"
#include "Card.hpp"
#include "Vertical.hpp"
#include <filesystem>
#include <mfapi.h>

namespace gdclip {
    Recorder::Recorder() {
        m_encodeThread = std::thread([this] { encodeLoop(); });
        m_verticalThread = std::thread([this] { verticalLoop(); });
        m_saveThread = std::thread([this] { saveLoop(); });
    }

    Recorder::~Recorder() {
        m_quit = true;
        m_frameCv.notify_all();
        m_tallCv.notify_all();
        m_jobCv.notify_all();
        if (m_encodeThread.joinable())
            m_encodeThread.join();
        if (m_verticalThread.joinable())
            m_verticalThread.join();
        if (m_saveThread.joinable())
            m_saveThread.join();
    }

    Config Recorder::config() const {
        std::lock_guard l(m_mutex);
        return m_cfg;
    }

    std::string Recorder::videoStatus() const {
        std::lock_guard l(m_mutex);
        return m_videoStatus;
    }

    double Recorder::historySeconds(Config const& c) const {
        double longest = 15;
        auto fit = [&](Rules const& r) {
            double s = std::max(r.deathSeconds + r.afterDeath, r.winSeconds + r.reaction) + 5;
            if (r.deathMode == (int)LengthMode::FullAttempt || r.winMode == (int)LengthMode::FullAttempt)
                s = std::max(s, c.bufferMinutes * 60.0 + r.reaction);
            longest = std::max(longest, s);
        };
        fit(c);
        for (auto const& [key, rules] : c.levels)
            fit(rules);
        return longest;
    }

    void Recorder::configure(
        Config const& cfg, std::wstring const& clipDir, std::wstring const& thumbDir,
        std::shared_ptr<VoiceModel const> model
    ) {
        if (browser.profileDir.empty())
            browser.profileDir = (std::filesystem::path(thumbDir).parent_path() / L"browser").wstring();
        {
            std::lock_guard l(m_mutex);
            m_cfg = cfg;
            m_clipDir = clipDir;
            m_thumbDir = thumbDir;
            m_model = std::move(model);
            m_fps = std::clamp(cfg.fps, 10, 240);
            m_height = cfg.height;
            m_history = historySeconds(cfg);
            if (m_gameRate)
                m_game.grow(soundSeconds());
            if (!cfg.enabled)
                m_session = false;
            else if (m_inLevel && !m_session)
                startSession();
        }
        updateDevices();
    }

    void Recorder::updateDevices() {
        std::lock_guard dl(m_deviceMutex);
        Config c;
        bool on, preview;
        {
            std::lock_guard l(m_mutex);
            c = m_cfg;
            on = m_active || m_preview;
            preview = m_preview;
        }
        updateSound(c, on, preview);

        std::string key = c.camId + "|" + std::to_string(c.camHeight) + "|" + std::to_string(c.camFps);
        if (!on || !c.cam)
            webcam.stop();
        else if (!webcam.running() || key != m_camKey) {
            webcam.start(c.camId, c.camHeight, c.camFps);
            m_camKey = key;
        }

        Heart::Options h{
            on ? (HeartSource)c.heart : HeartSource::Off,
            c.heartDevice,
            c.heartToken,
            c.heartFile,
            c.heartLink,
            c.heartPort
        };
        if (!(h == heart.options()))
            heart.start(h);

        std::vector<PageSource> pages;
        if (on)
            for (auto const& i : c.items)
                if (i.on && i.type == (int)ItemType::Browser)
                    pages.push_back({i.content, i.pageWidth, i.pageHeight});
        browser.show(pages);
    }

    void Recorder::updateSound(Config const& c, bool on, bool preview) {
        double seconds = soundSeconds();
        if (!on || !(c.mic || preview))
            mic.stop();
        else if (!mic.running() || mic.id() != c.micId)
            mic.start(c.micId, seconds);
        else
            mic.ring().grow(seconds);

        if (!on || !c.discord)
            discord.stop();
        else if (!discord.running())
            discord.start(AppAudio::discord(), seconds);
        else
            discord.ring().grow(seconds);
    }

    void Recorder::beginSession() {
        {
            std::lock_guard l(m_mutex);
            m_inLevel = true;
            if (!m_cfg.enabled)
                return;
            startSession();
        }
        updateDevices();
    }

    void Recorder::startSession() {
        if (!m_active)
            m_gameRate = 0;
        m_session = true;
        m_active = true;
    }

    void Recorder::endSession() {
        std::lock_guard l(m_mutex);
        m_inLevel = m_session = false;
    }

    void Recorder::flush(double seconds) {
        endSession();
        finishDue(now(), true);
        for (Ticks until = now() + secs(seconds); m_saving && now() < until;)
            Sleep(20);
    }

    void Recorder::setPreview(bool on) {
        {
            std::lock_guard l(m_mutex);
            m_preview = on;
        }
        updateDevices();
    }

    bool Recorder::wantsFrame(Ticks at) {
        if (!m_active)
            return false;
        int64_t slot = at / (kSecond / m_fps);
        if (slot == m_lastSlot)
            return false;
        m_lastSlot = slot;
        return true;
    }

    std::shared_ptr<Frame> Recorder::takeFrame(int w, int h) {
        std::lock_guard l(m_frameMutex);
        if (m_queue.size() >= 6) {
            ++m_dropped;
            return nullptr;
        }
        return pooled(w, h);
    }

    std::shared_ptr<Frame> Recorder::pooled(int w, int h) {
        std::shared_ptr<Frame> f;
        if (!m_pool.empty()) {
            f = std::move(m_pool.back());
            m_pool.pop_back();
        } else
            f = std::make_shared<Frame>();
        f->width = w;
        f->height = h;
        f->bgra.resize((size_t)w * h * 4);
        return f;
    }

    void Recorder::submit(std::shared_ptr<Frame> f) {
        {
            std::lock_guard l(m_frameMutex);
            m_queue.push_back(std::move(f));
        }
        m_frameCv.notify_one();
    }

    void Recorder::gameAudio(Ticks at, float const* pcm, int frames, int channels, int rate) {
        if (!m_active)
            return;
        if (m_gameRate != rate) {
            m_game.reset(rate, 2, soundSeconds());
            m_gameRate = rate;
        }
        m_game.write(at, pcm, frames, channels);
    }

    void Recorder::click(Ticks at) {
        if (!m_active)
            return;
        std::lock_guard l(m_clickMutex);
        m_clicks.push_back(at);
        while (!m_clicks.empty() && m_clicks.front() < at - secs(soundSeconds()))
            m_clicks.pop_front();
    }

    void Recorder::clip(ClipRequest r) {
        CardInfo card = stats().card;
        std::lock_guard l(m_mutex);
        if (!m_session)
            return;
        m_pending.push_back({std::move(r), std::move(card), nullptr});
        m_pendingCount = (int)m_pending.size();
    }

    static bool wantsRaw(Config const& cfg, ClipRequest const& r) {
        return cfg.raw == (int)RawMode::All || (cfg.raw == (int)RawMode::Wins && r.win);
    }

    Recorder::Job Recorder::makeJob(Pending const& p) {
        auto take = [&](Lane const& lane) {
            return Take{lane.fmt, lane.header, lane.packets.range(p.req.start, p.req.end)};
        };
        Job j;
        j.req = p.req;
        j.cfg = m_cfg;
        j.wide = take(m_wide);
        if (m_cfg.vertical)
            j.tall = take(m_tall);
        if (wantsRaw(m_cfg, p.req))
            j.raw = take(m_raw);
        j.card = p.card;
        j.thumb = p.thumb;
        j.clipDir = m_clipDir;
        j.thumbDir = m_thumbDir;
        j.model = m_model;
        std::lock_guard l(m_clickMutex);
        j.clicks.assign(m_clicks.begin(), m_clicks.end());
        return j;
    }

    void Recorder::finishDue(Ticks at, bool force) {
        std::vector<Job> ready;
        {
            std::lock_guard l(m_mutex);
            std::erase_if(m_pending, [&](Pending const& p) {
                if (!force && at < p.req.end + secs(.15))
                    return false;
                ready.push_back(makeJob(p));
                ++m_saving;
                return true;
            });
            m_pendingCount = (int)m_pending.size();
        }
        if (ready.empty())
            return;
        {
            std::lock_guard l(m_jobMutex);
            for (auto& j : ready)
                m_jobs.push_back(std::move(j));
        }
        m_jobCv.notify_one();
    }

    static std::shared_ptr<Image> shrink(Frame const& f) {
        auto t = std::make_shared<Image>();
        t->width = 320;
        t->height = std::max(2, 320 * f.height / f.width);
        t->bgra.resize((size_t)t->width * t->height * 4);
        for (int y = 0; y < t->height; ++y)
            for (int x = 0; x < t->width; ++x) {
                int x0 = x * f.width / t->width, x1 = std::max(x0 + 1, (x + 1) * f.width / t->width);
                int y0 = y * f.height / t->height, y1 = std::max(y0 + 1, (y + 1) * f.height / t->height);
                int sum[3]{}, n = 0;
                for (int yy = y0; yy < y1; ++yy)
                    for (int xx = x0; xx < x1; ++xx, ++n)
                        for (int k = 0; k < 3; ++k)
                            sum[k] += f.bgra[((size_t)yy * f.width + xx) * 4 + k];
                for (int k = 0; k < 3; ++k)
                    t->bgra[((size_t)y * t->width + x) * 4 + k] = (uint8_t)(sum[k] / n);
                t->bgra[((size_t)y * t->width + x) * 4 + 3] = 255;
            }
        return t;
    }

    bool Recorder::openLane(Lane& lane, VideoFormat const& want) {
        if (lane.open && !(want == lane.fmt)) {
            finishDue(now(), true);
            closeLane(lane);
        }
        if (lane.open || now() <= lane.retryAt)
            return lane.open;
        std::string error;
        lane.open = lane.encoder.open(want, error);
        if (!lane.open)
            lane.retryAt = now() + secs(3);
        std::lock_guard l(m_mutex);
        lane.fmt = want;
        lane.header.clear();
        lane.error = error;
        return lane.open;
    }

    void Recorder::closeLane(Lane& lane) {
        lane.encoder.close();
        lane.open = false;
        lane.packets.clear();
    }

    void Recorder::encode(Lane& lane, uint8_t const* bgra, Ticks at) {
        auto const& fmt = lane.fmt;
        lane.nv12.resize((size_t)fmt.width * fmt.height * 3 / 2);
        bgraToNv12(bgra, fmt.width, fmt.height, lane.nv12.data());
        lane.out.clear();
        Ticks tick = kSecond / fmt.fps;
        if (!lane.encoder.encode(lane.nv12.data(), at / tick * tick, lane.out)) {
            closeLane(lane);
            lane.retryAt = now() + secs(1);
            return;
        }
        for (auto& p : lane.out)
            lane.packets.push(p);
        if (lane.header.empty() && !lane.encoder.header().empty()) {
            std::lock_guard l(m_mutex);
            lane.header = lane.encoder.header();
        }
        lane.packets.trim(at - secs(m_history));
    }

    void Recorder::drawExtras(Overlay& overlay, uint8_t* bgra, int w, int h, Config const& cfg, Ticks at) {
        if (cfg.cam)
            if (auto img = webcam.latest())
                overlay.drawWebcam(bgra, w, h, *img, cfg);
        Stats st = stats();
        DrawContext ctx{at, heart.bpm(), mic.level(), &st, &browser};
        if (st.attemptStart)
            for (auto const& s : heart.history(st.attemptStart, at))
                ctx.peak = std::max(ctx.peak, s.bpm);
        if (cfg.heart != (int)HeartSource::Off && ctx.bpm) {
            overlay.drawHeart(bgra, w, h, ctx.bpm, heart.history(at - secs(31), at), at, cfg);
            overlay.drawPeak(bgra, w, h, cfg, ctx);
        }
        int slot = 0;
        for (auto const& i : cfg.items) {
            if (i.on)
                overlay.drawItem(bgra, w, h, slot, i, ctx);
            ++slot;
        }
    }

    static int verticalFps(Config const& cfg) {
        return std::clamp(std::min(cfg.fps, cfg.vFps), 10, 60);
    }

    void Recorder::sendVertical(Frame const& f, Config const& cfg) {
        int64_t slot = f.at / (kSecond / verticalFps(cfg));
        if (slot == m_tallSlot)
            return;
        m_tallSlot = slot;
        std::shared_ptr<Frame> copy;
        {
            std::lock_guard l(m_frameMutex);
            if (m_tallQueue.size() >= 4) {
                ++m_tallDropped;
                return;
            }
            copy = pooled(f.width, f.height);
        }
        copy->at = f.at;
        memcpy(copy->bgra.data(), f.bgra.data(), f.bgra.size());
        {
            std::lock_guard l(m_frameMutex);
            m_tallQueue.push_back(std::move(copy));
        }
        m_tallCv.notify_one();
    }

    std::shared_ptr<Frame>
    Recorder::nextFrame(std::condition_variable& cv, std::deque<std::shared_ptr<Frame>>& queue) {
        std::unique_lock l(m_frameMutex);
        cv.wait_for(l, std::chrono::milliseconds(100), [&] { return m_quit || !queue.empty(); });
        if (queue.empty())
            return nullptr;
        auto f = std::move(queue.front());
        queue.pop_front();
        return f;
    }

    void Recorder::recycle(std::shared_ptr<Frame> f) {
        std::lock_guard l(m_frameMutex);
        if (m_active && m_pool.size() < 8)
            m_pool.push_back(std::move(f));
    }

    void Recorder::showStatus(bool open) {
        std::lock_guard l(m_mutex);
        if (!open)
            m_videoStatus = "Can't record: " + m_wide.error;
        else if (m_wide.encoder.hardware())
            m_videoStatus = "Recording on the GPU";
        else
            m_videoStatus = "Recording on the CPU (no GPU encoder found)";
    }

    void Recorder::record(Frame& f, Overlay& overlay) {
        Config cfg = config();
        if (cfg.vertical)
            sendVertical(f, cfg);
        VideoFormat want{f.width, f.height, std::clamp(cfg.fps, 10, 240), std::clamp(cfg.mbps, 1, 150)};
        bool open = openLane(m_wide, want);
        showStatus(open);
        if (cfg.raw == (int)RawMode::Off) {
            if (m_raw.open)
                closeLane(m_raw);
        } else if (openLane(m_raw, want))
            encode(m_raw, f.bgra.data(), f.at);
        if (!open)
            return;
        drawExtras(overlay, f.bgra.data(), f.width, f.height, cfg, f.at);
        {
            std::lock_guard l(m_mutex);
            for (auto& p : m_pending)
                if (!p.thumb && f.at >= p.req.moment)
                    p.thumb = shrink(f);
        }
        encode(m_wide, f.bgra.data(), f.at);
    }

    bool Recorder::sessionOver() {
        std::lock_guard l(m_mutex);
        if (!m_active || m_session || !m_pending.empty())
            return false;
        m_active = false;
        return true;
    }

    void Recorder::goIdle() {
        closeLane(m_wide);
        closeLane(m_raw);
        auto saving = [&] {
            std::lock_guard l(m_jobMutex);
            return !m_jobs.empty();
        };
        while (saving() && !m_quit && !m_active)
            Sleep(20);
        if (!m_active) {
            std::lock_guard l(m_frameMutex);
            m_queue.clear();
            m_pool.clear();
        }
        updateDevices();
    }

    void Recorder::encodeLoop() {
        ComScope com;
        MFStartup(MF_VERSION);
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
        {
            Overlay overlay;
            while (!m_quit) {
                auto f = nextFrame(m_frameCv, m_queue);
                if (f && m_active)
                    record(*f, overlay);
                if (f)
                    recycle(std::move(f));
                finishDue(now(), false);
                if (sessionOver())
                    goIdle();
            }
            closeLane(m_wide);
            closeLane(m_raw);
        }
        MFShutdown();
    }

    void Recorder::recordVertical(
        Frame const& f, Config const& cfg, Overlay& overlay, std::vector<uint8_t>& canvas
    ) {
        int h = std::clamp(cfg.vHeight, 640, 1920) & ~15, w = h * 9 / 16 & ~1;
        if (!openLane(m_tall, {w, h, verticalFps(cfg), std::clamp(cfg.mbps * 2 / 3, 2, 100)}))
            return;
        canvas.resize((size_t)w * h * 4);
        Config tall = verticalConfig(cfg);
        int covered = 0;
        if (auto img = tall.cam ? webcam.latest() : nullptr) {
            Box cam = webcamBox(tall, w, h, (float)img->width / img->height);
            if (cam.y == 0 && cam.w == w && tall.camShape == (int)CamShape::Square)
                covered = cam.h;
        }
        drawVertical(canvas.data(), w, h, f.bgra.data(), f.width, f.height, cfg, covered);
        drawExtras(overlay, canvas.data(), w, h, tall, f.at);
        encode(m_tall, canvas.data(), f.at);
    }

    void Recorder::verticalLoop() {
        ComScope com;
        MFStartup(MF_VERSION);
        {
            Overlay overlay;
            std::vector<uint8_t> canvas;
            while (!m_quit) {
                auto f = nextFrame(m_tallCv, m_tallQueue);
                Config cfg = config();
                bool on = m_active && cfg.vertical;
                if (f && on)
                    recordVertical(*f, cfg, overlay, canvas);
                if (!on && m_tall.open)
                    closeLane(m_tall);
                if (f)
                    recycle(std::move(f));
            }
            closeLane(m_tall);
        }
        MFShutdown();
    }

    void Recorder::saveLoop() {
        ComScope com;
        MFStartup(MF_VERSION);
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        for (;;) {
            std::unique_lock l(m_jobMutex);
            m_jobCv.wait(l, [&] { return m_quit || !m_jobs.empty(); });
            if (m_jobs.empty())
                break;
            Job j = m_jobs.front();
            l.unlock();
            ClipResult r = save(j);
            if (onSaved)
                onSaved(r);
            l.lock();
            m_jobs.pop_front();
            --m_saving;
        }
        MFShutdown();
    }

    Ticks Recorder::Take::start() const {
        return video.front()->pts;
    }

    Ticks Recorder::Take::end() const {
        return video.back()->pts + kSecond / fmt.fps;
    }

    Ticks Recorder::addIntro(Take& take, int which, std::string& warning) {
        auto& intro = m_intros[which];
        if (intro.video.empty() || !(intro.fmt == take.fmt) || intro.header != take.header)
            intro = {take.fmt, take.header, makeIntro(take.fmt, take.header, warning)};
        if (intro.video.empty()) {
            warning = "no intro, " + warning;
            return 0;
        }
        Ticks len = (Ticks)intro.video.size() * (kSecond / take.fmt.fps), from = take.start() - len;
        std::vector<PacketPtr> all;
        for (auto& p : intro.video) {
            auto copy = std::make_shared<Packet>(*p);
            copy->pts += from;
            all.push_back(std::move(copy));
        }
        all.insert(all.end(), take.video.begin(), take.video.end());
        take.video = std::move(all);
        return len;
    }

    std::vector<float> Recorder::gameSound(Ticks from, Ticks to, size_t frames, float volume) {
        int rate = m_gameRate;
        if (!rate)
            return std::vector<float>(frames * 2, 0.f);
        auto pcm = resample(m_game.read(from, (to - from) * rate / kSecond + 64), 2, rate, 48000, frames);
        for (auto& v : pcm)
            v *= volume;
        return pcm;
    }

    std::vector<float>
    Recorder::micSound(Job const& j, Config const& cfg, Ticks from, Ticks to, size_t frames) {
        Ticks offset = cfg.micOffsetMs * 10'000ll, start = from - kSecond + offset;
        auto raw = mic.ring().read(start, (int64_t)frames + 96000);
        std::vector<Ticks> clicks;
        for (Ticks c : j.clicks)
            if (c > from - kSecond && c < to + kSecond)
                clicks.push_back(c + offset);
        static VoiceModel const none;
        auto clean = filterVoice(raw, start, clicks, cfg, j.model ? *j.model : none);
        std::vector<float> pcm(frames * 2);
        for (size_t i = 0; i < frames; ++i)
            pcm[i * 2] = pcm[i * 2 + 1] = clean[i + 48000] * cfg.micVolume;
        return pcm;
    }

    std::vector<float> Recorder::discordSound(Ticks from, size_t frames, float volume) {
        auto pcm = discord.ring().read(from, frames);
        pcm.resize(frames * 2);
        for (auto& v : pcm)
            v *= volume;
        return pcm;
    }

    static void limit(std::vector<float>& pcm) {
        for (auto& v : pcm)
            if (float a = std::abs(v); a > .8f)
                v = std::copysign(.8f + .2f * std::tanh((a - .8f) / .2f), v);
    }

    std::vector<AudioTrack> Recorder::mixAudio(Job const& j, Config const& cfg, Ticks from, Ticks to) {
        size_t frames = (size_t)((to - from) * 48000 / kSecond);
        std::vector<AudioTrack> tracks{{"Everything", std::vector<float>(frames * 2, 0.f)}};
        auto add = [&](char const* name, std::vector<float> pcm, bool mixed) {
            if (mixed)
                for (size_t i = 0; i < frames * 2; ++i)
                    tracks[0].stereo[i] += pcm[i];
            if (cfg.separateTracks)
                tracks.push_back({name, std::move(pcm)});
        };
        if (cfg.gameAudio)
            add("Game", gameSound(from, to, frames, cfg.gameVolume), true);
        if (cfg.mic)
            add("Mic", micSound(j, cfg, from, to, frames), true);
        if (cfg.discord)
            add("Discord", discordSound(from, frames, cfg.discordVolume),
                cfg.discordInMix || !cfg.separateTracks);
        limit(tracks[0].stereo);
        return tracks;
    }

    static std::vector<AudioTrack>
    cutTracks(std::vector<AudioTrack> tracks, Ticks skip, Ticks length, Ticks silence) {
        auto samples = [](Ticks t) {
            return (size_t)(t * 48000 / kSecond) * 2;
        };
        for (auto& t : tracks) {
            t.stereo.erase(t.stereo.begin(), t.stereo.begin() + std::min(samples(skip), t.stereo.size()));
            t.stereo.resize(samples(length));
            t.stereo.insert(t.stereo.begin(), samples(silence), 0.f);
        }
        return tracks;
    }

    static std::wstring freeName(std::wstring const& dir, std::string const& wanted) {
        std::wstring base;
        for (wchar_t c : widen(wanted))
            base += (c < 32 || wcschr(L"<>:\"/\\|?*", c)) ? L'_' : c;
        std::wstring name = base;
        std::error_code ec;
        for (int n = 2; std::filesystem::exists(dir + L"\\" + name + L".mp4", ec); ++n)
            name = base + L" (" + std::to_wstring(n) + L")";
        return name;
    }

    static void warn(ClipResult& r, std::string const& what) {
        r.warning += (r.warning.empty() ? "" : ", ") + what;
    }

    bool Recorder::writeTake(
        Job const& j, Take& take, int which, Config const& cfg, std::wstring const& path,
        std::vector<AudioTrack> const& audio, Ticks audioStart, ClipResult& r, std::string& error
    ) {
        Ticks const start = take.start(), length = take.end() - start;
        std::string problem;
        if (cfg.card && !j.card.name.empty() &&
            !burnCard(take.fmt, take.header, take.video, j.card, cfg, j.thumbDir + L"\\card.mp4", problem))
            warn(r, "no level card, " + problem);
        Ticks intro = cfg.intro ? addIntro(take, which, r.warning) : 0;
        auto tracks = cutTracks(audio, start - audioStart, length, intro);
        return writeMp4(path, take.fmt, take.header, take.video, tracks, error);
    }

    void Recorder::saveRaw(Job const& j, std::wstring const& name, ClipResult& r) {
        std::string error = "nothing was recorded yet";
        std::error_code ec;
        std::filesystem::create_directories(j.clipDir + L"\\Raw", ec);
        Config plain = j.cfg;
        plain.filter = (int)FilterMode::Off;
        plain.boostClicks = plain.discord = false;
        auto const& raw = j.raw;
        bool ok = !raw.video.empty() && writeMp4(
                                            j.clipDir + L"\\Raw\\" + name + L".mp4", raw.fmt, raw.header,
                                            raw.video, mixAudio(j, plain, raw.start(), raw.end()), error
                                        );
        if (!ok)
            warn(r, "no raw footage, " + error);
    }

    ClipResult Recorder::save(Job& j) {
        ClipResult r;
        if (j.wide.video.empty()) {
            r.error = "nothing was recorded yet";
            return r;
        }
        bool vertical = !j.tall.video.empty();
        Ticks from = j.wide.start(), to = j.wide.end();
        if (vertical) {
            from = std::min(from, j.tall.start());
            to = std::max(to, j.tall.end());
        }
        auto audio = mixAudio(j, j.cfg, from, to);

        std::error_code ec;
        std::filesystem::create_directories(j.clipDir, ec);
        std::filesystem::create_directories(j.thumbDir, ec);
        std::wstring name = freeName(j.clipDir, j.req.name);
        std::wstring path = j.clipDir + L"\\" + name + L".mp4";
        r.path = narrow(path);
        r.ok = writeTake(j, j.wide, 0, j.cfg, path, audio, from, r, r.error);
        r.seconds = (double)(j.wide.end() - j.wide.start()) / kSecond;
        if (r.ok && j.thumb)
            savePng(
                j.thumbDir + L"\\" + name + L".png", j.thumb->bgra.data(), j.thumb->width, j.thumb->height
            );
        if (j.cfg.vertical) {
            std::string error = "nothing was recorded yet";
            std::filesystem::create_directories(j.clipDir + L"\\Vertical", ec);
            std::wstring tall = j.clipDir + L"\\Vertical\\" + name + L".mp4";
            if (!vertical || !writeTake(j, j.tall, 1, verticalConfig(j.cfg), tall, audio, from, r, error))
                warn(r, "no vertical clip, " + error);
        }
        if (wantsRaw(j.cfg, j.req))
            saveRaw(j, name, r);
        return r;
    }
}
