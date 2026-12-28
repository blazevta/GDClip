#pragma once
#include "Common.hpp"
#include <atomic>
#include <thread>

namespace gdclip {
    struct Image {
        int width = 0, height = 0;
        std::vector<uint8_t> bgra;
    };

    using ImagePtr = std::shared_ptr<Image const>;

    class Webcam {
    public:
        static std::vector<Device> list();

        ~Webcam() {
            stop();
        }

        void start(std::string const& id, int height, int fps);
        void stop();

        bool running() const {
            return m_thread.joinable();
        }

        ImagePtr latest() const {
            std::lock_guard l(m_mutex);
            return m_latest;
        }

        std::string status() const {
            std::lock_guard l(m_mutex);
            return m_status;
        }

    private:
        void run();
        void session();

        void say(std::string s) {
            std::lock_guard l(m_mutex);
            m_status = std::move(s);
        }

        std::string m_id, m_status;
        int m_height = 720, m_fps = 30;
        mutable std::mutex m_mutex;
        ImagePtr m_latest;
        std::thread m_thread;
        std::atomic<bool> m_quit{false};
    };
}
