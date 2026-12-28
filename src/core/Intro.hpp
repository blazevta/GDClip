#pragma once
#include "Encoder.hpp"

namespace gdclip {
    constexpr double kIntroSeconds = 1.8;

    void drawIntro(uint8_t* bgra, int w, int h, double t);

    std::vector<PacketPtr>
    makeIntro(VideoFormat const& fmt, std::vector<uint8_t> const& header, std::string& error);
}
