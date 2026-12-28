#pragma once
#include "Rings.hpp"
#include <atomic>
#include <thread>

namespace gdclip {
    class Mic {
    public:
        static std::vector<Device> list();

        ~Mic() {
            stop();
        }

        void start(std::string const& id, double seconds);
        void stop();

        bool running() const {
            return m_thread.joinable();
        }

        std::string const& id() const {
            return m_id;
        }

        float level() const {
            return m_level;
        }

        bool ok() const {
            return m_ok;
        }

        AudioRing& ring() {
            return m_ring;
        }

    private:
        void run();
        bool session();
        std::string m_id;
        AudioRing m_ring;
        std::thread m_thread;
        std::atomic<bool> m_quit{false}, m_ok{false};
        std::atomic<float> m_level{0};
    };
}
