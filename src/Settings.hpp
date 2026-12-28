#pragma once
#include "core/Recorder.hpp"

namespace gdclip {
    Recorder& recorder();
    Config& config();
    void saveConfig();
    Rules& rules();
    void enterLevel(std::string const& key, std::string const& name);
    std::string const& levelName();
    bool ownRules();
    void setOwnRules(bool on);
    void loadConfig();

    std::string stamp();
    std::wstring clipFolder();
    std::wstring thumbFolder();

    std::shared_ptr<VoiceModel const> voiceModel();
    void setVoiceModel(std::shared_ptr<VoiceModel const> model);
    void clearVoiceModel();

}
