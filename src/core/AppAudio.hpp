#pragma once
#include "Rings.hpp"
#include <atomic>
#include <thread>

namespace gdclip {
    class AppAudio {
    public:
        static std::vector<std::wstring> const& discord();

        ~AppAudio() {
            stop();
        }

        void start(std::vector<std::wstring> const& programs, double seconds);
        void stop();

        bool running() const {
            return m_thread.joinable();
        }

        bool ok() const {
            return m_ok;
        }

        bool found() const {
            return m_found;
        }

        float level() const {
            return m_level;
        }

        AudioRing& ring() {
            return m_ring;
        }

    private:
        void run();
        void session(DWORD process);
        std::vector<std::wstring> m_programs;
        AudioRing m_ring;
        std::thread m_thread;
        std::atomic<bool> m_quit{false}, m_ok{false}, m_found{false};
        std::atomic<float> m_level{0};
    };
}
