#include "ClipMenu.hpp"
#include "../core/Vertical.hpp"

using namespace geode::prelude;

namespace gdclip::ui {
    void ClipMenu::whenPage() {
        auto& c = rules();
        toggle("Enabled", "", config().enabled);
        if (!levelName().empty()) {
            std::string note = "Only for " + levelName();
            toggle("Own settings for this level", note.c_str(), ownRules(), [this](bool on) {
                later([on](ClipMenu& menu) {
                    setOwnRules(on);
                    menu.showTab(When, true);
                });
            });
        }
        section("Clip on");
        toggle("New best", "", c.onBest);
        toggle("Level complete", "", c.onWin);
        toggle("Death past %", "", c.onPercent, true);
        if (c.onPercent)
            slider("Percent", "", c.percent, 1, 99, 1, wholePercent);
        toggle("Startpos runs", "Like 40-87%", c.onRun, true);
        if (c.onRun)
            slider("Shortest run", "", c.runLength, 5, 95, 5, wholePercent);
        toggle("Every death", "Uses a lot of storage", c.onEveryDeath);
        section("Deaths");
        options<int>("Clip length", "", c.deathMode, {{"Last seconds", 0}, {"Full attempt", 1}}, true);
        if (c.deathMode == 0)
            slider("Before death", "", c.deathSeconds, 2, 60, 1, seconds);
        slider("After death", "", c.afterDeath, 0, 10, .5f, fineSeconds);
        section("Completions");
        options<int>("Clip length ", "", c.winMode, {{"Full attempt", 1}, {"Last seconds", 0}}, true);
        if (c.winMode == 0)
            slider("Before the end", "", c.winSeconds, 5, 120, 5, seconds);
        slider("Reaction time", "Still records if you exit the level", c.reaction, 0, 60, 1, seconds);
        section("Also clip in");
        options<int>(
            "Noclip", "", c.noclip,
            {{"0 deaths only", (int)Noclip::NoDeaths},
             {"Less than 5 deaths", (int)Noclip::Under5},
             {"Less than 10 deaths", (int)Noclip::Under10},
             {"Never", (int)Noclip::Never},
             {"Always", (int)Noclip::Always}}
        );
        toggle("Practice mode", "", c.inPractice);
        toggle("Popup when a clip saves", "", config().notify);
        if (!config().levels.empty())
            section("Levels with their own settings");
        for (auto const& [key, r] : config().levels) {
            auto line = row(r.name.c_str(), "", 40);
            put(line, iconButton("trash", 11, col::Muted, [this, key = key] {
                    later([key](ClipMenu& menu) {
                        config().levels.erase(key);
                        saveConfig();
                        menu.showTab(When, true);
                    });
                }));
        }
    }

    void ClipMenu::videoPage() {
        auto& c = config();
        options<int>(
            "Resolution", "", c.height,
            {{"480p", 480},
             {"720p", 720},
             {"1080p", 1080},
             {"1440p", 1440},
             {"4K", 2160},
             {"Same as game", 0}}
        );
        options<int>(
            "Frame rate", "", c.fps, {{"30 fps", 30}, {"60 fps", 60}, {"120 fps", 120}, {"144 fps", 144}}
        );
        slider("Bitrate", "Higher = bigger files", c.mbps, 2, 60, 1, [](float v) {
            return fmt::format("{:.0f} Mbps", v);
        });
        slider("Max clip length", "Uses more RAM", c.bufferMinutes, 1, 15, 1, [](float v) {
            return fmt::format("{:.0f} min", v);
        });
        toggle("Intro", "Plays \"clipped with GDClip\" before the clip", c.intro);
        section("Raw footage");
        options<int>(
            "Save raw footage", "", c.raw,
            {{"Off", (int)RawMode::Off}, {"Wins only", (int)RawMode::Wins}, {"All clips", (int)RawMode::All}},
            true
        );
        if (c.raw != (int)RawMode::Off)
            status([] {
                return std::pair{
                    std::string("No overlays and no voice filter. Uses 2x the space and RAM."), col::Muted
                };
            });
        section("Storage");
        auto r = row("Folder", narrow(clipFolder()).c_str(), 80);
        put(r, button("Change", "folder", Look::Quiet, [this] {
                pickPath(true, [self = WeakRef(this)](std::string p) {
                    config().folder = p;
                    saveConfig();
                    if (auto s = self.lock())
                        if (s->m_tab == Video)
                            s->showTab(Video, true);
                });
            }));
    }

    static void resetVertical() {
        auto& c = config();
        Config const d;
        c.vZoom = d.vZoom;
        c.vFocus = d.vFocus;
        c.vGameY = d.vGameY;
        c.vCamX = d.vCamX;
        c.vCamY = d.vCamY;
        c.vCamSize = d.vCamSize;
        c.vCamShape = d.vCamShape;
        c.vHeartX = d.vHeartX;
        c.vHeartY = d.vHeartY;
        c.vHeartSize = d.vHeartSize;
        for (auto& i : c.items) {
            i.vx = i.vy = -1;
            i.vsize = 0;
            i.vOn = true;
        }
    }

    void ClipMenu::verticalPage() {
        auto& c = config();
        toggle("Vertical clips", "Saves a second 9:16 clip for TikTok and Shorts", c.vertical, true);
        if (!c.vertical)
            return;
        editor(true);
        options<int>("Resolution", "", c.vHeight, {{"720 x 1280", 1280}, {"1080 x 1920", 1920}});
        options<int>("Frame rate", "60 needs a good PC", c.vFps, {{"30 fps", 30}, {"60 fps", 60}});
        section("Game");
        slider("Zoom", "", c.vZoom, 1, 2.4f, .05f, percent);
        slider("Side", "Moves the picture left or right", c.vFocus, 0, 1, .05f, percent);
        toggle("Blurred background", "", c.vBlur);
        if (c.cam) {
            section("Webcam");
            toggle("Show webcam", "", c.vCam);
            slider("Webcam size", "", c.vCamSize, .1f, .6f, .005f, percent);
            options<int>(
                "Shape", "", c.vCamShape,
                {{"Square", (int)CamShape::Square},
                 {"Rounded", (int)CamShape::Rounded},
                 {"Circle", (int)CamShape::Circle}}
            );
        }
        if (c.heart != (int)HeartSource::Off) {
            section("Heart rate");
            toggle("Show heart rate", "", c.vHeart);
            slider("Heart rate size", "", c.vHeartSize, .04f, .2f, .005f, finePercent);
        }
        bool any = std::any_of(c.items.begin(), c.items.end(), [](Item& i) { return i.on; });
        if (any)
            section("Overlays");
        auto shown = verticalConfig(c).items;
        auto now = shown.begin();
        for (auto& i : c.items) {
            float size = (now++)->size;
            if (!i.on)
                continue;
            toggle(i.name.c_str(), "", i.vOn, true);
            if (!i.vOn)
                continue;
            slider("Size", "", size, .01f, .6f, .005f, finePercent, [&i](float v) { i.vsize = v; });
        }
        auto r = row("Reset layout", "", 80);
        put(r, button("Reset", nullptr, Look::Quiet, [this] {
                resetVertical();
                changed(true);
            }));
    }
}
