#include "VoiceFilter.hpp"
#include <fstream>
#include <numeric>

namespace gdclip {
    namespace {
        constexpr std::array<int, 9> kContext{-20, -10, -5, -2, 0, 2, 5, 10, 20};
        constexpr int kInputs = kFrameFeat * (int)kContext.size();
        constexpr int kOutputs = kBands + 1;
        constexpr int kSizes[] = {kInputs, 64, 40, kOutputs};
        constexpr int kLayers = (int)std::size(kSizes) - 1;
        constexpr size_t kSceneLen = kRate * 3;

        float dB(float v) {
            return std::pow(10.f, v / 20.f);
        }

        std::vector<float> shifted(std::vector<float> const& x, size_t at, size_t n, float ratio) {
            std::vector<float> o(n);
            for (size_t i = 0; i < n; ++i) {
                double p = at + i * (double)ratio;
                size_t k = (size_t)p % x.size();
                float r = (float)(p - std::floor(p));
                o[i] = x[k] * (1 - r) + x[(k + 1) % x.size()] * r;
            }
            return o;
        }

        void lowpass(std::vector<float>& x, float hz) {
            float a = 1 - std::exp(-6.2831853f * hz / kRate), y = 0, z = 0;
            for (auto& v : x) {
                y += a * (v - y);
                z += a * (y - z);
                v = z;
            }
        }

        void farAway(std::vector<float>& x, float cutoff) {
            lowpass(x, cutoff);
            for (int d : {1423, 2203, 3109, 4517}) {
                float g = .45f;
                for (size_t i = d; i < x.size(); ++i)
                    x[i] = x[i] * .8f + x[i - d] * g;
            }
        }

        float rms(std::vector<float> const& x) {
            double e = 0;
            for (float v : x)
                e += v * v;
            return (float)std::sqrt(e / std::max<size_t>(x.size(), 1)) + 1e-9f;
        }

        void amplify(std::vector<float>& x, float gain) {
            for (auto& v : x)
                v *= gain;
        }

        class Scenes {
        public:
            Scenes(
                std::vector<float> const& voice, std::vector<float> const& room, float voiceLevel,
                std::mt19937& rng
            )
                : m_voice(voice), m_room(room), m_level(voiceLevel),
                  m_haveRoom(room.size() > kRate * 3 && rms(room) > 1e-5f), m_rng(rng) {}

            std::vector<float> talking() {
                auto v = shifted(m_voice, (size_t)uni(0, (float)m_voice.size()), kSceneLen, uni(.95f, 1.06f));
                amplify(v, dB(uni(-9, 9)));
                return v;
            }

            std::vector<float> background(int n) {
                int kind = n % 5;
                std::vector<float> b;
                if (kind == 2 && (!m_haveRoom || n % 2))
                    b = music();
                else if (m_haveRoom && kind != 1) {
                    b = shifted(m_room, (size_t)uni(0, (float)m_room.size()), kSceneLen, uni(.94f, 1.07f));
                    amplify(b, dB(uni(-8, 8)));
                } else
                    b = otherPerson();
                addHiss(b);
                return b;
            }

        private:
            float uni(float a, float b) {
                return std::uniform_real_distribution<float>(a, b)(m_rng);
            }

            std::vector<float> music() {
                std::vector<float> b(kSceneLen, 0.f);
                float base = uni(90, 260), beat = uni(.12f, .5f), f0 = base;
                int harmonics = 2 + m_rng() % 7;
                for (size_t i = 0; i < kSceneLen; ++i) {
                    if (i % (size_t)(beat * kRate) == 0)
                        f0 = base * std::pow(2.f, (int)(m_rng() % 20) / 12.f);
                    float t = (float)i / kRate;
                    for (int h = 1; h <= harmonics; ++h)
                        b[i] += std::sin(6.2831853f * f0 * h * t) / h;
                }
                amplify(b, m_level * dB(uni(-32, -6)) / rms(b));
                return b;
            }

            std::vector<float> otherPerson() {
                float r = uni(0, 1) < .5f ? uni(.68f, .85f) : uni(1.2f, 1.5f);
                auto b = shifted(m_voice, (size_t)uni(0, (float)m_voice.size()), kSceneLen, r);
                farAway(b, uni(1200, 4500));
                amplify(b, m_level * dB(uni(-30, -9)) / rms(b));
                return b;
            }

            void addHiss(std::vector<float>& b) {
                float level = m_level * dB(uni(-55, -28)), y = 0, a = uni(.03f, .6f);
                std::normal_distribution<float> gauss;
                for (auto& s : b) {
                    y += a * (gauss(m_rng) - y);
                    s += y * level / std::sqrt(a / (2 - a));
                }
            }

            std::vector<float> const& m_voice;
            std::vector<float> const& m_room;
            float m_level;
            bool m_haveRoom;
            std::mt19937& m_rng;
        };

        float muteSilence(std::vector<float>& voice, std::string& error) {
            auto spec = analyse(voice, false);
            std::vector<float> level(spec.frames);
            for (int f = 0; f < spec.frames; ++f)
                level[f] = std::accumulate(spec.bands[f].begin(), spec.bands[f].end(), 0.f);
            auto sorted = level;
            std::sort(sorted.begin(), sorted.end());
            float quiet = sorted[sorted.size() / 10], loud = sorted[sorted.size() * 9 / 10];
            if (loud < 1e-4f) {
                error = "That was almost silent, check your mic.";
                return 0;
            }
            float gate = std::max(quiet * 6, loud * .002f);
            if (gate > loud * .5f)
                gate = loud * .1f;

            std::vector<char> on(spec.frames);
            for (int f = 0; f < spec.frames; ++f)
                if (level[f] > gate)
                    for (int g = std::max(0, f - 6); g <= std::min(spec.frames - 1, f + 12); ++g)
                        on[g] = 1;
            float gain = 0;
            for (size_t i = 0; i < voice.size(); ++i) {
                gain += ((on[i / kHop] ? 1.f : 0.f) - gain) * .004f;
                voice[i] *= gain;
            }
            if (std::count(on.begin(), on.end(), 1) < 250) {
                error = "Not enough talking, try again.";
                return 0;
            }
            return std::sqrt(loud / kFft) + 1e-9f;
        }

        void
        addTargets(std::vector<float>& targets, Spectrum const& voice, Spectrum const& back, float talkGate) {
            for (int i = 0; i < voice.frames; ++i) {
                float energy = 0;
                for (int k = 0; k < kBands; ++k) {
                    float v = voice.bands[i][k], b = back.bands[i][k];
                    energy += v;
                    targets.push_back(v < 1e-9f ? 0.f : std::sqrt(v / (v + b + 1e-8f)));
                }
                targets.push_back(energy > talkGate ? 1.f : 0.f);
            }
        }

        struct Weights {
            std::vector<float> grad, mean, var;

            explicit Weights(size_t n) : grad(n), mean(n), var(n) {}

            void adam(std::vector<float>& p, int step, float rate, float decay) {
                float c1 = 1 - std::pow(.9f, (float)step), c2 = 1 - std::pow(.999f, (float)step);
                for (size_t i = 0; i < p.size(); ++i) {
                    float g = grad[i];
                    mean[i] = .9f * mean[i] + .1f * g;
                    var[i] = .999f * var[i] + .001f * g * g;
                    p[i] -= rate * (mean[i] / c1 / (std::sqrt(var[i] / c2) + 1e-8f) + decay * p[i]);
                }
                std::fill(grad.begin(), grad.end(), 0.f);
            }
        };
    }

    void VoiceModel::forward(float const* x, std::vector<std::vector<float>>& act) const {
        act.resize(m_layers.size());
        for (size_t l = 0; l < m_layers.size(); ++l) {
            auto const& L = m_layers[l];
            float const* in = l ? act[l - 1].data() : x;
            act[l].resize(L.out);
            for (int o = 0; o < L.out; ++o) {
                float const* w = &L.w[(size_t)o * L.in];
                float s0 = L.b[o], s1 = 0, s2 = 0, s3 = 0;
                int i = 0;
                for (; i + 4 <= L.in; i += 4) {
                    s0 += w[i] * in[i];
                    s1 += w[i + 1] * in[i + 1];
                    s2 += w[i + 2] * in[i + 2];
                    s3 += w[i + 3] * in[i + 3];
                }
                for (; i < L.in; ++i)
                    s0 += w[i] * in[i];
                float s = s0 + s1 + s2 + s3;
                act[l][o] = l + 1 == m_layers.size() ? 1 / (1 + std::exp(-s)) : (s > 0 ? s : .05f * s);
            }
        }
    }

    void VoiceModel::gather(float const* features, int frames, int f, float* out) const {
        for (int c : kContext) {
            float const* p = features + (size_t)std::clamp(f + c, 0, frames - 1) * kFrameFeat;
            for (int i = 0; i < kFrameFeat; ++i)
                *out++ = (p[i] - m_mean[i]) / m_std[i];
        }
    }

    std::vector<std::vector<float>> VoiceModel::run(std::vector<float> const& features) const {
        int const frames = (int)(features.size() / kFrameFeat);
        std::vector<std::vector<float>> out(frames), act;
        std::vector<float> in(kInputs);
        for (int f = 0; f < frames; ++f) {
            gather(features.data(), frames, f, in.data());
            forward(in.data(), act);
            out[f] = act.back();
        }
        return out;
    }

    void VoiceModel::normalise(std::vector<float> const& features) {
        size_t const total = features.size() / kFrameFeat;
        m_mean.assign(kFrameFeat, 0.f);
        m_std.assign(kFrameFeat, 0.f);
        for (size_t f = 0; f < total; ++f)
            for (int i = 0; i < kFrameFeat; ++i)
                m_mean[i] += features[f * kFrameFeat + i] / total;
        for (size_t f = 0; f < total; ++f)
            for (int i = 0; i < kFrameFeat; ++i) {
                float d = features[f * kFrameFeat + i] - m_mean[i];
                m_std[i] += d * d / total;
            }
        for (auto& s : m_std)
            s = std::sqrt(s) + .05f;
    }

    void VoiceModel::addLayers(std::mt19937& rng) {
        m_layers.clear();
        for (int l = 0; l < kLayers; ++l) {
            Layer L;
            L.in = kSizes[l];
            L.out = kSizes[l + 1];
            L.w.resize((size_t)L.in * L.out);
            L.b.assign(L.out, 0.f);
            std::normal_distribution<float> init(0.f, std::sqrt(2.f / L.in));
            for (auto& w : L.w)
                w = init(rng);
            m_layers.push_back(std::move(L));
        }
    }

    void VoiceModel::fit(
        std::vector<float> const& features, std::vector<float> const& targets,
        std::vector<int> const& sceneFrames, std::mt19937& rng, std::atomic<float>& progress
    ) {
        std::vector<Weights> weights, biases;
        for (auto const& L : m_layers) {
            weights.emplace_back(L.w.size());
            biases.emplace_back(L.b.size());
        }
        std::vector<std::pair<int, int>> scenes;
        int start = 0;
        for (int frames : sceneFrames) {
            scenes.push_back({start, frames});
            start += frames;
        }

        constexpr int kSteps = 3600, kBatch = 48;
        std::vector<std::vector<float>> act;
        std::vector<float> x(kInputs), delta, prev;
        std::normal_distribution<float> jitter(0.f, .25f);

        auto learn = [&](float const* target) {
            delta.assign(kOutputs, 0.f);
            for (int o = 0; o < kOutputs; ++o) {
                float e = act.back()[o] - target[o];
                if (e < 0)
                    e *= 1.35f;
                delta[o] = e * (o == kBands ? 4.f : 1.f) / kBatch;
            }
            for (int l = kLayers - 1; l >= 0; --l) {
                auto const& L = m_layers[l];
                float const* in = l ? act[l - 1].data() : x.data();
                prev.assign(L.in, 0.f);
                for (int o = 0; o < L.out; ++o) {
                    float d = delta[o];
                    float const* w = &L.w[(size_t)o * L.in];
                    float* g = &weights[l].grad[(size_t)o * L.in];
                    biases[l].grad[o] += d;
                    for (int i = 0; i < L.in; ++i)
                        g[i] += d * in[i];
                    if (l)
                        for (int i = 0; i < L.in; ++i)
                            prev[i] += d * w[i];
                }
                for (int i = 0; l && i < L.in; ++i)
                    prev[i] *= in[i] > 0 ? 1.f : .05f;
                delta.swap(prev);
            }
        };

        for (int step = 1; step <= kSteps; ++step) {
            for (int s = 0; s < kBatch; ++s) {
                auto [at, len] = scenes[rng() % scenes.size()];
                int f = (int)(rng() % len);
                gather(&features[(size_t)at * kFrameFeat], len, f, x.data());
                for (auto& v : x)
                    v += jitter(rng);
                forward(x.data(), act);
                learn(&targets[(size_t)(at + f) * kOutputs]);
            }
            float rate =
                2.5e-3f * (step < kSteps * .6f ? 1.f : 1.f - (step - kSteps * .6f) / (kSteps * .42f));
            for (int l = 0; l < kLayers; ++l) {
                weights[l].adam(m_layers[l].w, step, rate, .004f);
                biases[l].adam(m_layers[l].b, step, rate, 0.f);
            }
            if (step % 50 == 0)
                progress = .3f + .7f * step / kSteps;
        }
    }

    bool VoiceModel::train(
        std::vector<float> const& voiceIn, std::vector<float> const& roomIn, std::atomic<float>& progress,
        std::string& error, uint32_t seed
    ) {
        progress = 0;
        if (voiceIn.size() < kRate * 4) {
            error = "Record a few more seconds.";
            return false;
        }
        auto voice = voiceIn, room = roomIn;
        highpass(voice, 90);
        highpass(room, 90);
        float const level = muteSilence(voice, error);
        if (!level)
            return false;

        std::mt19937 rng(seed);
        Scenes scenes(voice, room, level, rng);
        constexpr int kScenes = 120;
        float const talkGate = level * level * kFft * 2e-4f;
        std::vector<float> features, targets;
        std::vector<int> sceneFrames;
        for (int n = 0; n < kScenes; ++n) {
            std::vector<float> v(kSceneLen, 0.f), b(kSceneLen, 0.f), mix(kSceneLen);
            if (n % 4 != 3)
                v = scenes.talking();
            if (n % 6 != 0)
                b = scenes.background(n);
            for (size_t i = 0; i < kSceneLen; ++i)
                mix[i] = v[i] + b[i];
            auto spec = analyse(mix, false);
            auto f = frameFeatures(spec, mix);
            features.insert(features.end(), f.begin(), f.end());
            addTargets(targets, analyse(v, false), analyse(b, false), talkGate);
            sceneFrames.push_back(spec.frames);
            progress = .3f * (n + 1) / kScenes;
        }
        normalise(features);
        addLayers(rng);
        fit(features, targets, sceneFrames, rng, progress);
        progress = 1;
        return true;
    }

    bool VoiceModel::save(std::wstring const& path) const {
        std::ofstream f(path.c_str(), std::ios::binary);
        auto put = [&](std::vector<float> const& v) {
            uint32_t n = (uint32_t)v.size();
            f.write((char const*)&n, 4);
            f.write((char const*)v.data(), n * 4ll);
        };
        f.write("GDCV1\0\0\0", 8);
        put(m_mean);
        put(m_std);
        for (auto const& L : m_layers) {
            put(L.w);
            put(L.b);
        }
        return f.good();
    }

    bool VoiceModel::load(std::wstring const& path) {
        std::ifstream f(path.c_str(), std::ios::binary);
        char magic[8]{};
        if (!f.read(magic, 8) || memcmp(magic, "GDCV1\0\0\0", 8))
            return false;
        auto get = [&](std::vector<float>& v, size_t expect) {
            uint32_t n = 0;
            if (!f.read((char*)&n, 4) || n != expect)
                return false;
            v.resize(n);
            return (bool)f.read((char*)v.data(), n * 4ll);
        };
        VoiceModel m;
        if (!get(m.m_mean, kFrameFeat) || !get(m.m_std, kFrameFeat))
            return false;
        for (int l = 0; l < kLayers; ++l) {
            Layer L;
            L.in = kSizes[l];
            L.out = kSizes[l + 1];
            if (!get(L.w, (size_t)L.in * L.out) || !get(L.b, L.out))
                return false;
            m.m_layers.push_back(std::move(L));
        }
        *this = std::move(m);
        return true;
    }
}
