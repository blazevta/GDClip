#pragma once
#include "Common.hpp"
#include <atomic>
#include <map>

namespace gdclip {
    struct ClipName {
        std::string level, what, when;
        int percent = 0;
    };

    ClipName parseClipName(std::string const& stem);

    struct MontageClip {
        std::wstring path;
        std::string label, when;
        int percent = 0;
    };

    std::map<std::string, std::vector<MontageClip>> progressClips(std::wstring const& folder);

    bool makeMontage(
        std::vector<MontageClip> const& clips, std::wstring const& path, int mbps,
        std::atomic<float>& progress, std::string& error
    );
}
