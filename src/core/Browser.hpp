#pragma once
#include "Webcam.hpp"
#include <map>

namespace gdclip {
    struct PageSource {
        std::string url;
        int width = 800, height = 600;
        auto operator<=>(PageSource const&) const = default;
    };

    class Browser {
    public:
        ~Browser() {
            stop();
        }

        void show(std::vector<PageSource> pages);
        void stop();
        ImagePtr latest(PageSource const& p) const;

        std::string status() const {
            std::lock_guard l(m_mutex);
            return m_status;
        }

        std::wstring profileDir;

        static std::vector<std::wstring> installed();

        void startWith(int n) {
            m_try = n;
        }

        static std::string cleanUrl(std::string url);

    private:
        struct Page {
            PageSource source;
            std::string session;
        };

        enum { kCreate = 0, kAttach = 100, kNavigate = 200 };

        void run(std::vector<PageSource> pages);
        bool launch();
        bool startProcess(std::wstring const& exe);
        void closeProcess();
        void readMessages();
        void send(
            std::string const& method, std::string const& params, std::string const& session = {}, int id = 0
        );
        void handle(std::string const& msg);
        void onPicture(std::string const& msg);
        void onReply(int id, std::string const& msg);
        void openPage(Page const& page, int id);

        void say(std::string s) {
            std::lock_guard l(m_mutex);
            m_status = std::move(s);
        }

        std::vector<PageSource> m_wanted;
        mutable std::mutex m_mutex;
        std::map<PageSource, ImagePtr> m_images;
        std::string m_status;
        std::vector<Page> m_pages;
        std::thread m_thread;
        std::atomic<bool> m_quit{false};
        std::atomic<HANDLE> m_job{nullptr};
        HANDLE m_in = nullptr, m_out = nullptr;
        int m_nextId = 1000;
        unsigned m_try = 0;
        bool m_gotFrame = false;
    };

    ImagePtr decodeImage(void const* data, size_t size);
}
