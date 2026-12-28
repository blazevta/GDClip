#pragma once
#include "AppAudio.hpp"
#include "Config.hpp"
#include "Encoder.hpp"
#include "Heart.hpp"
#include "Intro.hpp"
#include "Mic.hpp"
#include "Overlay.hpp"
#include "VoiceFilter.hpp"
#include "Webcam.hpp"
#include <condition_variable>
#include <deque>

namespace gdclip {
    struct Frame {
        int width = 0, height = 0;
        Ticks at = 0;
        std::vector<uint8_t> bgra;
    };

    struct ClipRequest {
        std::string name;
        Ticks start = 0;
        Ticks end = 0;
        Ticks moment = 0;
        bool win = false;
    };

    struct ClipResult {
        bool ok = false;
        std::string path, error, warning;
        double seconds = 0;
    };

    class Recorder {
    public:
        Recorder();
        ~Recorder();

        void configure(
            Config const& cfg, std::wstring const& clipDir, std::wstring const& thumbDir,
            std::shared_ptr<VoiceModel const> model
        );
        Config config() const;

        void beginSession();
        void endSession();
        void flush(double seconds);
        void setPreview(bool on);

        bool active() const {
            return m_active;
        }

        int targetHeight() const {
            return m_height;
        }

        bool wantsFrame(Ticks at);
        std::shared_ptr<Frame> takeFrame(int w, int h);
        void submit(std::shared_ptr<Frame> f);

        void gameAudio(Ticks at, float const* pcm, int frames, int channels, int rate);
        void click(Ticks at);

        void updateStats(std::function<void(Stats&)> const& fn) {
            std::lock_guard l(m_statsMutex);
            fn(m_stats);
        }

        Stats stats() const {
            std::lock_guard l(m_statsMutex);
            return m_stats;
        }

        void clip(ClipRequest r);

        int pendingClips() const {
            return m_pendingCount + m_saving;
        }

        std::function<void(ClipResult)> onSaved;

        Mic mic;
        AppAudio discord;
        Webcam webcam;
        Heart heart;
        Browser browser;
        std::string videoStatus() const;

        size_t memoryUsed() const {
            return m_wide.packets.bytes() + m_tall.packets.bytes() + m_raw.packets.bytes();
        }

        int droppedFrames() const {
            return m_dropped;
        }

        int droppedVertical() const {
            return m_tallDropped;
        }

    private:
        struct Take {
            VideoFormat fmt;
            std::vector<uint8_t> header;
            std::vector<PacketPtr> video;
            Ticks start() const;
            Ticks end() const;
        };

        struct Lane {
            H264Encoder encoder;
            PacketRing packets;
            VideoFormat fmt;
            std::vector<uint8_t> header, nv12;
            std::vector<PacketPtr> out;
            std::string error;
            bool open = false;
            Ticks retryAt = 0;
        };

        struct Job {
            ClipRequest req;
            Config cfg;
            Take wide, tall, raw;
            CardInfo card;
            std::shared_ptr<Image> thumb;
            std::vector<Ticks> clicks;
            std::wstring clipDir, thumbDir;
            std::shared_ptr<VoiceModel const> model;
        };

        struct Pending {
            ClipRequest req;
            CardInfo card;
            std::shared_ptr<Image> thumb;
        };

        double historySeconds(Config const& c) const;
        void startSession();

        double soundSeconds() const {
            return m_history + 40;
        }

        void updateDevices();
        void updateSound(Config const& c, bool on, bool preview);
        void encodeLoop();
        void verticalLoop();
        bool openLane(Lane& lane, VideoFormat const& want);
        void encode(Lane& lane, uint8_t const* bgra, Ticks at);
        void closeLane(Lane& lane);
        void drawExtras(Overlay& overlay, uint8_t* bgra, int w, int h, Config const& cfg, Ticks at);
        void sendVertical(Frame const& f, Config const& cfg);
        std::shared_ptr<Frame> pooled(int w, int h);
        std::shared_ptr<Frame>
        nextFrame(std::condition_variable& cv, std::deque<std::shared_ptr<Frame>>& queue);
        void recycle(std::shared_ptr<Frame> f);
        void record(Frame& f, Overlay& overlay);
        void
        recordVertical(Frame const& f, Config const& cfg, Overlay& overlay, std::vector<uint8_t>& canvas);
        void showStatus(bool open);
        bool sessionOver();
        void goIdle();
        void saveLoop();
        Job makeJob(Pending const& p);
        void finishDue(Ticks at, bool force);
        ClipResult save(Job& j);
        void saveRaw(Job const& j, std::wstring const& name, ClipResult& r);
        bool writeTake(
            Job const& j, Take& take, int which, Config const& cfg, std::wstring const& path,
            std::vector<AudioTrack> const& audio, Ticks audioStart, ClipResult& r, std::string& error
        );
        Ticks addIntro(Take& take, int which, std::string& warning);
        std::vector<float> gameSound(Ticks from, Ticks to, size_t frames, float volume);
        std::vector<float> micSound(Job const& j, Config const& cfg, Ticks from, Ticks to, size_t frames);
        std::vector<float> discordSound(Ticks from, size_t frames, float volume);
        std::vector<AudioTrack> mixAudio(Job const& j, Config const& cfg, Ticks from, Ticks to);

        mutable std::mutex m_mutex;
        Config m_cfg;
        std::wstring m_clipDir, m_thumbDir;
        std::shared_ptr<VoiceModel const> m_model;
        bool m_inLevel = false, m_session = false, m_preview = false;
        std::mutex m_deviceMutex;
        mutable std::mutex m_statsMutex;
        Stats m_stats;
        std::string m_camKey;

        std::atomic<bool> m_active{false}, m_quit{false};
        std::atomic<int64_t> m_lastSlot{-1};
        std::atomic<int> m_fps{60}, m_height{1080}, m_pendingCount{0}, m_saving{0}, m_dropped{0},
            m_tallDropped{0};

        std::mutex m_frameMutex;
        std::condition_variable m_frameCv, m_tallCv;
        std::deque<std::shared_ptr<Frame>> m_queue, m_tallQueue;
        std::vector<std::shared_ptr<Frame>> m_pool;

        Lane m_wide, m_tall, m_raw;
        int64_t m_tallSlot = -1;
        std::string m_videoStatus;

        AudioRing m_game;
        std::atomic<int> m_gameRate{0};
        std::atomic<double> m_history{60};
        std::mutex m_clickMutex;
        std::deque<Ticks> m_clicks;

        std::vector<Pending> m_pending;

        std::mutex m_jobMutex;
        std::condition_variable m_jobCv;
        std::deque<Job> m_jobs;
        Take m_intros[2];
        std::thread m_encodeThread, m_verticalThread, m_saveThread;
    };
}
