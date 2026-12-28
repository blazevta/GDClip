#pragma once
#include "Common.hpp"
#include "Config.hpp"
#include <atomic>
#include <deque>
#include <thread>

namespace gdclip {
    class Heart {
    public:
        struct Sample {
            Ticks at;
            int bpm;
        };

        struct Options {
            HeartSource source = HeartSource::Off;
            std::string device, token, file, link;
            int port = 9000;
            bool operator==(Options const&) const = default;
        };

        ~Heart() {
            stop();
        }

        void start(Options o);
        void stop();

        Options const& options() const {
            return m_opt;
        }

        int bpm() const;
        std::vector<Sample> history(Ticks from, Ticks to) const;

        std::string status() const {
            std::lock_guard l(m_mutex);
            return m_status;
        }

        std::vector<Device> found() const {
            std::lock_guard l(m_mutex);
            return m_found;
        }

        static int parseMeasurement(uint8_t const* d, size_t n);
        static int parseText(std::string const& s);
        static int parseLink(std::string const& body);
        static int parseOsc(uint8_t const* d, size_t n);

    private:
        void run();
        void bluetooth();
        uint64_t findMonitor();
        void pulsoid();
        void file();
        void link();
        void osc();
        void push(int bpm);

        void say(std::string s) {
            std::lock_guard l(m_mutex);
            m_status = std::move(s);
        }

        bool wait(int ms);
        Options m_opt;
        mutable std::mutex m_mutex;
        std::deque<Sample> m_samples;
        std::vector<Device> m_found;
        std::string m_status;
        std::thread m_thread;
        std::atomic<bool> m_quit{false};
    };
}
