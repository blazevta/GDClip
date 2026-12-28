#include "Dsp.hpp"

namespace gdclip {
    namespace {
        void fft(std::vector<cpx>& a, bool inverse) {
            size_t n = a.size();
            for (size_t i = 1, j = 0; i < n; ++i) {
                size_t bit = n >> 1;
                for (; j & bit; bit >>= 1)
                    j ^= bit;
                j ^= bit;
                if (i < j)
                    std::swap(a[i], a[j]);
            }
            static std::vector<cpx> const tw = [] {
                std::vector<cpx> t(kFft / 2);
                for (int i = 0; i < kFft / 2; ++i)
                    t[i] = std::polar(1.f, -6.2831853f * i / kFft);
                return t;
            }();
            for (size_t len = 2; len <= n; len <<= 1) {
                size_t step = kFft / len;
                for (size_t i = 0; i < n; i += len) {
                    for (size_t k = 0; k < len / 2; ++k) {
                        cpx w = tw[k * step];
                        if (inverse)
                            w = std::conj(w);
                        cpx u = a[i + k], v = a[i + k + len / 2] * w;
                        a[i + k] = u + v;
                        a[i + k + len / 2] = u - v;
                    }
                }
            }
            if (inverse)
                for (auto& x : a)
                    x /= (float)n;
        }

        std::vector<float> const& window() {
            static std::vector<float> const w = [] {
                std::vector<float> v(kWin);
                for (int i = 0; i < kWin; ++i)
                    v[i] = std::sin(3.14159265f * (i + .5f) / kWin);
                return v;
            }();
            return w;
        }

        std::vector<std::array<float, 2>> pitchTrack(std::vector<float> const& x, int frames) {
            std::vector<float> d(x.size() / 4 + 1, 0.f);
            for (size_t i = 0; i + 4 <= x.size(); i += 4)
                d[i / 4] = (x[i] + x[i + 1] + x[i + 2] + x[i + 3]) * .25f;
            std::vector<std::array<float, 2>> out(frames, {0.f, 0.f});
            constexpr int len = 360, minLag = 28, maxLag = 170;
            for (int f = 0; f < frames; ++f) {
                int64_t at = (int64_t)f * kHop / 4 - (len + maxLag) / 2;
                if (at < 0 || at + len + maxLag >= (int64_t)d.size())
                    continue;
                float const* p = &d[at];
                float e0 = 1e-9f;
                for (int i = 0; i < len; ++i)
                    e0 += p[i] * p[i];
                float best = 0;
                int bestLag = 0;
                for (int lag = minLag; lag < maxLag; lag += 1) {
                    float c = 0, e1 = 1e-9f;
                    for (int i = 0; i < len; i += 2) {
                        c += p[i] * p[i + lag];
                        e1 += p[i + lag] * p[i + lag];
                    }
                    float r = 2 * c / std::sqrt(e0 * e1 * 2);
                    if (r > best * 1.03f) {
                        best = r;
                        bestLag = lag;
                    }
                }
                best = std::min(best, 1.f);
                out[f] = {best, bestLag && best > .4f ? std::log2(12000.f / bestLag / 150.f) * best : 0.f};
            }
            return out;
        }
    }

    std::vector<Bands> const& bandWeights() {
        static auto const table = [] {
            auto mel = [](float f) {
                return 1127.f * std::log(1 + f / 700.f);
            };
            auto inv = [](float m) {
                return 700.f * (std::exp(m / 1127.f) - 1);
            };
            std::array<float, kBands> centre;
            for (int b = 0; b < kBands; ++b)
                centre[b] = inv(mel(80) + (mel(16000) - mel(80)) * b / (kBands - 1));
            std::vector<Bands> t(kBins);
            for (int k = 0; k < kBins; ++k) {
                t[k].fill(0);
                float f = (float)k * kRate / kFft;
                if (f <= centre[0]) {
                    t[k][0] = 1;
                    continue;
                }
                if (f >= centre[kBands - 1]) {
                    t[k][kBands - 1] = 1;
                    continue;
                }
                int b = 0;
                while (centre[b + 1] < f)
                    ++b;
                float r = (f - centre[b]) / (centre[b + 1] - centre[b]);
                t[k][b] = 1 - r;
                t[k][b + 1] = r;
            }
            return t;
        }();
        return table;
    }

    Spectrum analyse(std::vector<float> const& x, bool keepBins) {
        Spectrum s;
        s.frames = (int)(x.size() / kHop) + 1;
        s.bands.resize(s.frames);
        if (keepBins)
            s.bins.resize(s.frames);
        auto const& w = window();
        auto const& bw = bandWeights();
        std::vector<cpx> buf(kFft);
        for (int f = 0; f < s.frames; ++f) {
            std::fill(buf.begin(), buf.end(), cpx{});
            int64_t at = (int64_t)f * kHop - kWin / 2;
            for (int i = 0; i < kWin; ++i) {
                int64_t p = at + i;
                if (p >= 0 && p < (int64_t)x.size())
                    buf[i] = x[p] * w[i];
            }
            fft(buf, false);
            s.bands[f].fill(0);
            for (int k = 0; k < kBins; ++k) {
                float e = std::norm(buf[k]);
                for (int b = 0; b < kBands; ++b)
                    if (bw[k][b] > 0)
                        s.bands[f][b] += e * bw[k][b];
            }
            if (keepBins)
                s.bins[f].assign(buf.begin(), buf.begin() + kBins);
        }
        return s;
    }

    std::vector<float> synthesise(Spectrum const& s, size_t samples) {
        std::vector<float> out(samples, 0.f);
        auto const& w = window();
        std::vector<cpx> buf(kFft);
        for (int f = 0; f < s.frames; ++f) {
            for (int k = 0; k < kBins; ++k)
                buf[k] = s.bins[f][k];
            for (int k = kBins; k < kFft; ++k)
                buf[k] = std::conj(buf[kFft - k]);
            fft(buf, true);
            int64_t at = (int64_t)f * kHop - kWin / 2;
            for (int i = 0; i < kWin; ++i) {
                int64_t p = at + i;
                if (p >= 0 && p < (int64_t)samples)
                    out[p] += buf[i].real() * w[i];
            }
        }
        return out;
    }

    std::vector<float> frameFeatures(Spectrum const& s, std::vector<float> const& x) {
        std::vector<float> feat((size_t)s.frames * kFrameFeat);
        auto pitch = pitchTrack(x, s.frames);
        for (int f = 0; f < s.frames; ++f) {
            float* p = &feat[(size_t)f * kFrameFeat];
            for (int b = 0; b < kBands; ++b)
                p[b] = std::log10(s.bands[f][b] + 1e-7f);
            p[kBands] = pitch[f][0];
            p[kBands + 1] = pitch[f][1];
        }
        return feat;
    }

    void highpass(std::vector<float>& x, float hz) {
        float a = std::exp(-6.2831853f * hz / kRate);
        for (int pass = 0; pass < 2; ++pass) {
            float px = 0, py = 0;
            for (auto& v : x) {
                float y = a * (py + v - px);
                px = v;
                py = y;
                v = y;
            }
        }
    }

    std::vector<float> resample(std::vector<float> const& in, int ch, int from, int to, size_t outFrames) {
        size_t inFrames = in.size() / ch;
        std::vector<float> out(outFrames * ch, 0.f);
        if (from == to) {
            std::copy_n(in.begin(), std::min(in.size(), out.size()), out.begin());
            return out;
        }
        constexpr int half = 16, phases = 512;
        float cut = std::min(1.f, (float)to / from) * .97f;
        std::vector<float> table((phases + 1) * half * 2);
        for (int p = 0; p <= phases; ++p)
            for (int i = 0; i < half * 2; ++i) {
                double t = i - half + 1 - (double)p / phases;
                double s = std::abs(t) < 1e-9
                               ? 1
                               : std::sin(3.14159265358979 * t * cut) / (3.14159265358979 * t * cut);
                double w = std::abs(t) >= half ? 0 : .5 + .5 * std::cos(3.14159265358979 * t / half);
                table[p * half * 2 + i] = (float)(s * w * cut);
            }
        for (size_t o = 0; o < outFrames; ++o) {
            double pos = (double)o * from / to;
            int64_t base = (int64_t)pos;
            float const* k = &table[(int)((pos - base) * phases + .5) * half * 2];
            for (int i = 0; i < half * 2; ++i) {
                int64_t s = base + i - half + 1;
                if (s < 0 || s >= (int64_t)inFrames)
                    continue;
                for (int c = 0; c < ch; ++c)
                    out[o * ch + c] += in[s * ch + c] * k[i];
            }
        }
        return out;
    }
}
