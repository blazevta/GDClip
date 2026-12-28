#pragma once
#include <cstdint>
#include <vector>

namespace gdclip::capture {
    void onFrame();
    constexpr int ShotW = 480, ShotH = 270;
    std::vector<uint8_t>& lastShot();
    void hookAudio();
}
