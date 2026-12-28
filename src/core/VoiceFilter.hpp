#pragma once
#include "Common.hpp"
#include "Config.hpp"
#include "Dsp.hpp"
#include <random>

namespace gdclip {
    class VoiceModel {
    public:
        bool ready() const {
            return !m_layers.empty();
        }

        bool train(
            std::vector<float> const& voice, std::vector<float> const& room, std::atomic<float>& progress,
            std::string& error, uint32_t seed = 1
        );
        bool save(std::wstring const& path) const;
        bool load(std::wstring const& path);
        std::vector<std::vector<float>> run(std::vector<float> const& features) const;

    private:
        struct Layer {
            int in = 0, out = 0;
            std::vector<float> w, b;
        };

        void forward(float const* x, std::vector<std::vector<float>>& act) const;

        void gather(float const* features, int frames, int f, float* out) const;
        void normalise(std::vector<float> const& features);
        void addLayers(std::mt19937& rng);
        void
        fit(std::vector<float> const& features, std::vector<float> const& targets,
            std::vector<int> const& sceneFrames, std::mt19937& rng, std::atomic<float>& progress);

        std::vector<Layer> m_layers;
        std::vector<float> m_mean, m_std;
    };

    std::vector<float> filterVoice(
        std::vector<float> const& mic, Ticks start, std::vector<Ticks> const& clicks, Config const& cfg,
        VoiceModel const& model
    );
}
