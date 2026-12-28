#pragma once
#include "Browser.hpp"
#include "Config.hpp"
#include "Heart.hpp"
#include "Webcam.hpp"

namespace gdclip {
    struct Box {
        int x, y, w, h;
    };

    Box webcamBox(Config const& cfg, int frameW, int frameH, float camAspect);
    Box heartBox(Config const& cfg, int frameW, int frameH);

    Box place(float x, float y, int w, int h, int frameW, int frameH);

    struct CardInfo {
        std::string name, creator, difficulty;
        int attempts = 0;
        ImagePtr face;
    };

    struct Stats {
        std::string level, creator;
        CardInfo card;
        int attempt = 1, best = 0, deaths = 0, clicks = 0, fps = 0;
        float percent = 0;
        bool platformer = false, held[2]{};
        Ticks attemptStart = 0, sessionStart = 0, wonAt = 0;
        std::deque<Ticks> presses;
        int cps(Ticks at) const;
    };

    struct DrawContext {
        Ticks at = 0;
        int bpm = 0;
        float mic = 0;
        Stats const* stats = nullptr;
        Browser const* browser = nullptr;
        int peak = 0;
    };

    std::string fillTokens(std::string const& text, DrawContext const& ctx);
    std::vector<std::string> const& overlayFonts();

    struct Rgb {
        uint8_t r, g, b;
        char const* name;
    };

    std::vector<Rgb> const& overlayColors();

    class Overlay {
    public:
        Overlay();
        ~Overlay();
        void drawWebcam(uint8_t* bgra, int w, int h, Image const& cam, Config const& cfg);
        void drawHeart(
            uint8_t* bgra, int w, int h, int bpm, std::vector<Heart::Sample> const& history, Ticks at,
            Config const& cfg
        );

        void drawPeak(uint8_t* bgra, int w, int h, Config const& cfg, DrawContext const& ctx);
        Box drawItem(uint8_t* bgra, int w, int h, int slot, Item const& item, DrawContext const& ctx);

    private:
        struct Panel;
        struct Look;
        std::map<int, std::unique_ptr<Panel>> m_panels;
        ULONG_PTR m_gdi = 0;
        std::vector<uint8_t> m_panel;
        int m_panelW = 0, m_panelH = 0;
        Ticks m_panelAt = 0;
    };
}
