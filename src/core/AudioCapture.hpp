#pragma once
#include "Rings.hpp"
#include <audioclient.h>

namespace gdclip {
    WAVEFORMATEX floatFormat(int channels);
    HRESULT readPackets(IAudioCaptureClient* cap, AudioRing& ring, int channels, std::atomic<float>& level);
}
