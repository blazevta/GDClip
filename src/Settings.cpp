#include "Settings.hpp"
#include <Geode/Geode.hpp>
#include <ctime>
#include <shlobj.h>

using namespace geode::prelude;

namespace gdclip {
    namespace {
        Config g_config;
        std::string g_level, g_levelName;
        std::shared_ptr<VoiceModel const> g_model;

        std::wstring saveDir() {
            return widen(Mod::get()->getSaveDir().string());
        }

        std::wstring modelPath() {
            return saveDir() + L"\\voice.gdclip";
        }

        template <class F>
        void eachRule(Rules& c, F&& f) {
            f("onBest", c.onBest);
            f("onWin", c.onWin);
            f("onPercent", c.onPercent);
            f("percent", c.percent);
            f("onRun", c.onRun);
            f("runLength", c.runLength);
            f("onEveryDeath", c.onEveryDeath);
            f("inPractice", c.inPractice);
            f("noclip", c.noclip);
            f("deathMode", c.deathMode);
            f("deathSeconds", c.deathSeconds);
            f("afterDeath", c.afterDeath);
            f("winMode", c.winMode);
            f("winSeconds", c.winSeconds);
            f("reaction", c.reaction);
        }

        template <class F>
        void eachField(Config& c, F&& f) {
            eachRule(c, f);
            f("enabled", c.enabled);
            f("height", c.height);
            f("fps", c.fps);
            f("mbps", c.mbps);
            f("bufferMinutes", c.bufferMinutes);
            f("intro", c.intro);
            f("raw", c.raw);
            f("card", c.card);
            f("cardX", c.cardX);
            f("cardY", c.cardY);
            f("cardSize", c.cardSize);
            f("cardSeconds", c.cardSeconds);
            f("vertical", c.vertical);
            f("vHeight", c.vHeight);
            f("vFps", c.vFps);
            f("vZoom", c.vZoom);
            f("vFocus", c.vFocus);
            f("vGameY", c.vGameY);
            f("vBlur", c.vBlur);
            f("vCam", c.vCam);
            f("vCamX", c.vCamX);
            f("vCamY", c.vCamY);
            f("vCamSize", c.vCamSize);
            f("vCamShape", c.vCamShape);
            f("vHeart", c.vHeart);
            f("vHeartX", c.vHeartX);
            f("vHeartY", c.vHeartY);
            f("vHeartSize", c.vHeartSize);
            f("gameAudio", c.gameAudio);
            f("gameVolume", c.gameVolume);
            f("mic", c.mic);
            f("micId", c.micId);
            f("micVolume", c.micVolume);
            f("micOffsetMs", c.micOffsetMs);
            f("separateTracks", c.separateTracks);
            f("discord", c.discord);
            f("discordVolume", c.discordVolume);
            f("discordInMix", c.discordInMix);
            f("boostClicks", c.boostClicks);
            f("clickBoost", c.clickBoost);
            f("filter", c.filter);
            f("strictness", c.strictness);
            f("keepClicks", c.keepClicks);
            f("cam", c.cam);
            f("camId", c.camId);
            f("camHeight", c.camHeight);
            f("camFps", c.camFps);
            f("camX", c.camX);
            f("camY", c.camY);
            f("camSize", c.camSize);
            f("camMirror", c.camMirror);
            f("camShape", c.camShape);
            f("camBorder", c.camBorder);
            f("heart", c.heart);
            f("heartDevice", c.heartDevice);
            f("heartToken", c.heartToken);
            f("heartFile", c.heartFile);
            f("heartLink", c.heartLink);
            f("heartPort", c.heartPort);
            f("heartX", c.heartX);
            f("heartY", c.heartY);
            f("heartSize", c.heartSize);
            f("heartGraph", c.heartGraph);
            f("heartPeak", c.heartPeak);
            f("folder", c.folder);
            f("notify", c.notify);
        }

        template <class F>
        void eachItemField(Item& i, F&& f) {
            f("type", i.type);
            f("name", i.name);
            f("content", i.content);
            f("x", i.x);
            f("y", i.y);
            f("size", i.size);
            f("opacity", i.opacity);
            f("color", i.color);
            f("font", i.font);
            f("background", i.background);
            f("pageWidth", i.pageWidth);
            f("pageHeight", i.pageHeight);
            f("on", i.on);
            f("vx", i.vx);
            f("vy", i.vy);
            f("vsize", i.vsize);
            f("vOn", i.vOn);
        }

        struct Load {
            matjson::Value const& json;

            template <class T>
            void operator()(char const* name, T& field) const {
                if (json.contains(name))
                    field = json[name].template as<T>().unwrapOr(field);
            }
        };

        struct Save {
            matjson::Value& json;

            template <class T>
            void operator()(char const* name, T& field) const {
                json[name] = field;
            }
        };

        void apply() {
            Config c = g_config;
            static_cast<Rules&>(c.levels[""]) = c;
            static_cast<Rules&>(c) = rules();
            recorder().configure(c, clipFolder(), thumbFolder(), g_model);
        }
    }

    Recorder& recorder() {
        static Recorder* r = new Recorder();
        return *r;
    }

    Config& config() {
        return g_config;
    }

    Rules& rules() {
        auto it = g_config.levels.find(g_level);
        return it == g_config.levels.end() ? static_cast<Rules&>(g_config) : it->second;
    }

    void enterLevel(std::string const& key, std::string const& name) {
        g_level = key;
        g_levelName = name;
        apply();
    }

    std::string const& levelName() {
        return g_levelName;
    }

    bool ownRules() {
        return g_config.levels.contains(g_level);
    }

    void setOwnRules(bool on) {
        if (!on)
            g_config.levels.erase(g_level);
        else if (!g_level.empty() && !ownRules()) {
            auto& r = g_config.levels[g_level];
            static_cast<Rules&>(r) = g_config;
            r.name = g_levelName;
        }
        saveConfig();
    }

    void loadConfig() {
        auto json = Mod::get()->getSavedValue<matjson::Value>("config", matjson::Value::object());
        eachField(g_config, Load{json});
        if (json.contains("items") && json["items"].isArray()) {
            g_config.items.clear();
            for (auto const& v : json["items"])
                eachItemField(g_config.items.emplace_back(), Load{v});
        }
        if (json.contains("levels") && json["levels"].isObject())
            for (auto const& v : json["levels"]) {
                auto& r = g_config.levels[v.getKey().value_or("")];
                eachRule(r, Load{v});
                Load{v}("name", r.name);
            }
        auto model = std::make_shared<VoiceModel>();
        if (model->load(modelPath()))
            g_model = model;
        apply();
    }

    void saveConfig() {
        auto json = matjson::Value::object();
        eachField(g_config, Save{json});
        auto items = matjson::Value::array();
        for (auto& i : g_config.items) {
            auto v = matjson::Value::object();
            eachItemField(i, Save{v});
            items.push(v);
        }
        json["items"] = items;
        auto levels = matjson::Value::object();
        for (auto& [key, r] : g_config.levels) {
            auto v = matjson::Value::object();
            eachRule(r, Save{v});
            v["name"] = r.name;
            levels[key] = v;
        }
        json["levels"] = levels;
        Mod::get()->setSavedValue("config", json);
        apply();
    }

    std::string stamp() {
        std::time_t t = std::time(nullptr);
        std::tm tm{};
        localtime_s(&tm, &t);
        char buf[32];
        std::strftime(buf, sizeof buf, "%Y-%m-%d %H.%M.%S", &tm);
        return buf;
    }

    std::wstring clipFolder() {
        if (!g_config.folder.empty())
            return widen(g_config.folder);
        PWSTR path = nullptr;
        std::wstring out = saveDir();
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Videos, 0, nullptr, &path)))
            out = path;
        CoTaskMemFree(path);
        return out + L"\\GDClip";
    }

    std::wstring thumbFolder() {
        return saveDir() + L"\\thumbs";
    }

    std::shared_ptr<VoiceModel const> voiceModel() {
        return g_model;
    }

    void setVoiceModel(std::shared_ptr<VoiceModel const> model) {
        g_model = std::move(model);
        if (g_model)
            g_model->save(modelPath());
        apply();
    }

    void clearVoiceModel() {
        g_model.reset();
        DeleteFileW(modelPath().c_str());
        apply();
    }
}
