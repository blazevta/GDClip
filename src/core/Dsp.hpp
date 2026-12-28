#pragma once
#include "Common.hpp"
#include <array>
#include <complex>

namespace gdclip {
    constexpr int kRate = 48000, kHop = 480, kWin = 960, kFft = 1024, kBins = kFft / 2 + 1;
    constexpr int kBands = 26, kFrameFeat = kBands + 2;

    using cpx = std::complex<float>;
    using Bands = std::array<float, kBands>;

    struct Spectrum {
        int frames = 0;
        std::vector<std::vector<cpx>> bins;
        std::vector<Bands> bands;
    };

    Spectrum analyse(std::vector<float> const& x, bool keepBins);
    std::vector<float> synthesise(Spectrum const& s, size_t samples);
    std::vector<Bands> const& bandWeights();
    std::vector<float> frameFeatures(Spectrum const& s, std::vector<float> const& x);

    void highpass(std::vector<float>& x, float hz);

    std::vector<float>
    resample(std::vector<float> const& in, int channels, int from, int to, size_t outFrames);
}
