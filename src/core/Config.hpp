#pragma once
#include <list>
#include <map>
#include <string>

namespace gdclip {
    enum class LengthMode { Seconds, FullAttempt };
    enum class FilterMode { Off, Noise, MyVoice };
    enum class CamShape { Square, Rounded, Circle };
    enum class Noclip { Always, NoDeaths, Never, Under5, Under10 };
    enum class RawMode { Off, Wins, All };
    enum class HeartSource { Off, Bluetooth, Pulsoid, File, Link, Osc };

    enum class ItemType { Browser, Image, Text, Progress, Clicks, Voice };

    struct Item {
        int type = (int)ItemType::Text;
        std::string name;
        std::string content;
        float x = 0.f, y = 0.f, size = 0.08f, opacity = 1.f;
        int color = 0, font = 0;
        bool background = true;
        int pageWidth = 800, pageHeight = 600;
        bool on = true;
        float vx = -1.f, vy = -1.f, vsize = 0.f;
        bool vOn = true;
    };

    struct Rules {
        bool onBest = true;
        bool onWin = true;
        bool onPercent = false;
        int percent = 50;
        bool onRun = true;
        int runLength = 30;
        bool onEveryDeath = false;
        bool inPractice = false;
        int noclip = (int)Noclip::NoDeaths;

        int deathMode = (int)LengthMode::Seconds;
        float deathSeconds = 5.f;
        float afterDeath = 1.f;
        int winMode = (int)LengthMode::FullAttempt;
        float winSeconds = 20.f;
        float reaction = 15.f;
    };

    struct LevelRules : Rules {
        std::string name;
    };

    struct Config : Rules {
        bool enabled = true;
        std::map<std::string, LevelRules> levels;

        int height = 1080;
        int fps = 60;
        int mbps = 14;
        int bufferMinutes = 4;
        bool intro = false;
        int raw = (int)RawMode::Off;

        bool card = true;
        float cardX = 0.f;
        float cardY = 1.f;
        float cardSize = .16f;
        float cardSeconds = 4.f;

        bool vertical = false;
        int vHeight = 1920;
        int vFps = 30;
        float vZoom = 1.25f;
        float vFocus = .4f;
        float vGameY = .515f;
        bool vBlur = true;
        bool vCam = true;
        float vCamX = .5f;
        float vCamY = 0.f;
        float vCamSize = .317f;
        int vCamShape = (int)CamShape::Square;
        bool vHeart = true;
        float vHeartX = .5f;
        float vHeartY = .8f;
        float vHeartSize = .1f;

        bool gameAudio = true;
        float gameVolume = 1.f;
        bool mic = true;
        std::string micId;
        float micVolume = 1.f;
        int micOffsetMs = 0;
        bool separateTracks = false;
        bool discord = false;
        float discordVolume = 1.f;
        bool discordInMix = true;
        bool boostClicks = true;
        float clickBoost = 1.5f;

        int filter = (int)FilterMode::MyVoice;
        float strictness = 0.9f;
        bool keepClicks = true;

        bool cam = false;
        std::string camId;
        int camHeight = 720;
        int camFps = 30;
        float camX = 1.f;
        float camY = 0.f;
        float camSize = 0.28f;
        bool camMirror = true;
        int camShape = (int)CamShape::Rounded;
        bool camBorder = true;

        int heart = (int)HeartSource::Off;
        std::string heartDevice;
        std::string heartToken;
        std::string heartFile;
        std::string heartLink;
        int heartPort = 9000;
        float heartX = 0.f;
        float heartY = 1.f;
        float heartSize = 0.12f;
        bool heartGraph = true;
        bool heartPeak = true;

        std::string folder;
        bool notify = true;

        std::list<Item> items;
    };
}
