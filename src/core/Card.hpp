#pragma once
#include "Encoder.hpp"
#include "Overlay.hpp"

namespace gdclip {
    Image makeCard(CardInfo const& info, Config const& cfg, int frameW, int frameH);
    Box cardBox(Config const& cfg, Image const& card, int frameW, int frameH);
    Box drawCard(uint8_t* bgra, int w, int h, CardInfo const& info, Config const& cfg);

    bool burnCard(
        VideoFormat const& fmt, std::vector<uint8_t> const& header, std::vector<PacketPtr>& video,
        CardInfo const& info, Config const& cfg, std::wstring const& temp, std::string& error
    );
}
