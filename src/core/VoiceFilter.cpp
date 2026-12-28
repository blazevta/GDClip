#include "VoiceFilter.hpp"

namespace gdclip {
    namespace {
        void noiseGains(Spectrum const& s, std::vector<Bands>& gains) {
            constexpr int span = 150;
            for (int b = 0; b < kBands; ++b) {
                std::vector<float> smooth(s.frames);
                float y = s.frames ? s.bands[0][b] : 0;
                for (int f = 0; f < s.frames; ++f)
                    smooth[f] = y += .2f * (s.bands[f][b] - y);
                float g = 1;
                for (int f = 0; f < s.frames; ++f) {
                    float lo = 1e30f;
                    for (int k = std::max(0, f - span); k <= std::min(s.frames - 1, f + span); k += 3)
                        lo = std::min(lo, smooth[k]);
                    float want = std::clamp(1 - 2.6f * lo / (s.bands[f][b] + 1e-9f), .06f, 1.f);
                    g += (want - g) * (want > g ? .7f : .25f);
                    gains[f][b] = g;
                }
            }
        }

        struct Click {
            int64_t at;
            bool heard;
        };

        std::vector<Click>
        findClicks(std::vector<float> const& raw, Ticks start, std::vector<Ticks> const& times) {
            auto hp = raw;
            highpass(hp, 1500);
            constexpr int block = 96;
            std::vector<Click> out;
            std::vector<float> level;
            for (Ticks t : times) {
                int64_t at = (t - start) * kRate / kSecond;
                int64_t lo = at - kRate * 60 / 1000, hi = at + kRate * 80 / 1000, best = at;
                float bestRise = 0, loudest = 0, floor_ = 1e-9f;
                level.clear();
                for (int64_t p = lo; p < hi; p += block) {
                    if (p < 0 || p + block > (int64_t)hp.size())
                        continue;
                    float e = 0;
                    for (int i = 0; i < block; ++i)
                        e += hp[p + i] * hp[p + i];
                    float rise = e - floor_ * 2;
                    if (rise > bestRise) {
                        bestRise = rise;
                        loudest = e;
                        best = p;
                    }
                    floor_ += (e - floor_) * .3f;
                    level.push_back(e);
                }
                if (level.empty())
                    continue;
                std::nth_element(level.begin(), level.begin() + level.size() / 2, level.end());
                out.push_back({best, loudest > 1e-6f && loudest > level[level.size() / 2] * 8});
            }
            return out;
        }

        std::vector<float> clickMask(std::vector<Click> const& clicks, size_t size, bool heardOnly) {
            std::vector<float> mask(size, 0.f);
            constexpr int pre = kRate * 5 / 1000, body = kRate * 35 / 1000, tail = kRate * 30 / 1000, in = 96;
            for (auto& c : clicks) {
                if (heardOnly && !c.heard)
                    continue;
                for (int64_t i = -pre; i < body + tail; ++i) {
                    int64_t p = c.at + i;
                    if (p < 0 || p >= (int64_t)size)
                        continue;
                    float w = i < -pre + in ? (float)(i + pre) / in
                              : i < body    ? 1.f
                                            : 1.f - (float)(i - body) / tail;
                    mask[p] = std::max(mask[p], w);
                }
            }
            return mask;
        }

        void mixClicks(
            std::vector<float>& out, std::vector<float> const& mic, Ticks start,
            std::vector<Ticks> const& times, Config const& cfg
        ) {
            bool filtered = cfg.filter != (int)FilterMode::Off;
            if (times.empty() || (filtered && !cfg.keepClicks))
                return;
            auto clicks = findClicks(mic, start, times);
            if (filtered) {
                auto mask = clickMask(clicks, out.size(), false);
                auto src = mic;
                highpass(src, 200);
                for (size_t i = 0; i < out.size(); ++i)
                    out[i] += (src[i] - out[i]) * mask[i];
            }
            if (cfg.boostClicks && cfg.clickBoost > 1) {
                auto mask = clickMask(clicks, out.size(), true);
                auto src = mic;
                highpass(src, 1000);
                for (size_t i = 0; i < out.size(); ++i)
                    out[i] += src[i] * mask[i] * (cfg.clickBoost - 1);
            }
        }

        std::vector<float> talkGate(std::vector<float> const& talk, float strictness) {
            int const frames = (int)talk.size();
            std::vector<float> open(frames, 0.f);
            float up = .30f + .55f * strictness, down = up * .55f;
            bool talking = false;
            for (int f = 0; f < frames; ++f) {
                float s = 0;
                int n = 0;
                for (int k = std::max(0, f - 7); k <= std::min(frames - 1, f + 7); ++k, ++n)
                    s += talk[k];
                talking = s / n > (talking ? down : up);
                if (talking)
                    for (int k = std::max(0, f - 8); k <= std::min(frames - 1, f + 12); ++k)
                        open[k] = 1;
            }
            return open;
        }

        void voiceGains(
            VoiceModel const& model, Spectrum const& spec, std::vector<float> const& x, float strictness,
            std::vector<Bands>& gains, std::vector<float>& open
        ) {
            auto const out = model.run(frameFeatures(spec, x));
            std::vector<float> talk(spec.frames);
            for (int f = 0; f < spec.frames; ++f)
                talk[f] = out[f][kBands];
            open = talkGate(talk, strictness);
            float power = .6f + .8f * strictness;
            Bands g{};
            for (int f = 0; f < spec.frames; ++f)
                for (int b = 0; b < kBands; ++b) {
                    float want = std::max(std::pow(out[f][b], power), .03f);
                    g[b] += (want - g[b]) * (want > g[b] ? .8f : .4f);
                    gains[f][b] = g[b];
                }
        }

        void applyGains(Spectrum& spec, std::vector<Bands> const& gains, std::vector<float> const& open) {
            auto const& weights = bandWeights();
            float gate = 0;
            for (int f = 0; f < spec.frames; ++f) {
                gate += (open[f] - gate) * (open[f] > gate ? .6f : .2f);
                float volume = open[f] == 0 && gate < .02f ? 0.f : gate;
                for (int k = 0; k < kBins; ++k) {
                    float g = 0;
                    for (int b = 0; b < kBands; ++b)
                        g += weights[k][b] * gains[f][b];
                    spec.bins[f][k] *= g * volume;
                }
            }
        }
    }

    std::vector<float> filterVoice(
        std::vector<float> const& mic, Ticks start, std::vector<Ticks> const& clicks, Config const& cfg,
        VoiceModel const& model
    ) {
        if (mic.empty())
            return mic;
        if (cfg.filter == (int)FilterMode::Off) {
            auto out = mic;
            mixClicks(out, mic, start, clicks, cfg);
            return out;
        }
        auto x = mic;
        highpass(x, 90);
        auto spec = analyse(x, true);
        std::vector<Bands> gains(spec.frames);
        std::vector<float> open(spec.frames, 1.f);

        if (cfg.filter == (int)FilterMode::MyVoice && model.ready())
            voiceGains(model, spec, x, cfg.strictness, gains, open);
        else
            noiseGains(spec, gains);
        applyGains(spec, gains, open);
        auto out = synthesise(spec, x.size());
        mixClicks(out, mic, start, clicks, cfg);
        return out;
    }
}
