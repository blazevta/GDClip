#pragma once
#include "Overlay.hpp"

namespace gdclip {
    Box gameBox(Config const& cfg, int w, int h);
    Config verticalConfig(Config const& cfg);

    void resize(
        uint8_t const* src, int srcW, int srcH, float x, float y, float cropW, float cropH, uint8_t* dst,
        int dstW, Box where
    );

    void drawVertical(
        uint8_t* out, int w, int h, uint8_t const* game, int gw, int gh, Config const& cfg, int covered = 0
    );
}
