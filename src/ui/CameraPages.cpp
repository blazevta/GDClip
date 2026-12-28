#include "ClipMenu.hpp"

using namespace geode::prelude;

namespace gdclip::ui {
    void ClipMenu::webcamPage() {
        auto& c = config();
        toggle("Webcam", "", c.cam, true);
        if (!c.cam)
            return;
        editor();
        status([] {
            auto s = recorder().webcam.status();
            bool live = (bool)recorder().webcam.latest();
            return std::pair{
                s.empty() ? std::string("Starting...")
                : live    ? "Live, " + s
                          : s,
                live ? col::Good : col::Ember
            };
        });
        devices("Camera", "", c.camId, Webcam::list(), "Default");
        options<int>("Resolution", "", c.camHeight, {{"480p", 480}, {"720p", 720}, {"1080p", 1080}});
        options<int>("FPS", "", c.camFps, {{"15 fps", 15}, {"24 fps", 24}, {"30 fps", 30}, {"60 fps", 60}});
        corner("Corner", c.camX, c.camY);
        slider("Size", "", c.camSize, .12f, .6f, .01f, percent);
        options<int>(
            "Shape", "", c.camShape,
            {{"Rounded", (int)CamShape::Rounded},
             {"Square", (int)CamShape::Square},
             {"Circle", (int)CamShape::Circle}}
        );
        toggle("Mirror", "", c.camMirror);
        toggle("Outline", "", c.camBorder);
    }

    void ClipMenu::heartPage() {
        auto& c = config();
        options<int>(
            "Source", "", c.heart,
            {{"Off", (int)HeartSource::Off},
             {"Bluetooth", (int)HeartSource::Bluetooth},
             {"Pulsoid", (int)HeartSource::Pulsoid},
             {"Web link", (int)HeartSource::Link},
             {"OSC", (int)HeartSource::Osc},
             {"Text file", (int)HeartSource::File}},
            true
        );
        if (c.heart == (int)HeartSource::Off) {
            row("Bluetooth", "Any strap or watch that broadcasts heart rate (Polar, Garmin, Coospo...)", 10);
            row("Pulsoid", "Apple Watch and anything else the app supports", 10);
            row("Web link", "A page that returns your heart rate", 10);
            row("OSC", "VRChat heart rate apps", 10);
            row("Text file",
                "For apps that write it to a file. If yours has an OBS widget, add it in Overlays as "
                "a web page.",
                10);
            return;
        }
        status([] {
            auto s = recorder().heart.status();
            int bpm = recorder().heart.bpm();
            return std::pair{
                bpm         ? fmt::format("Connected, {} bpm", bpm)
                : s.empty() ? std::string("Starting...")
                            : s,
                bpm ? col::Good : col::Ember
            };
        });
        heartSource();
        editor();
        corner("Corner", c.heartX, c.heartY);
        slider("Size", "", c.heartSize, .06f, .3f, .01f, percent);
        toggle("Graph", "", c.heartGraph);
        toggle("Show peak after a win", "Like \"Peaked at 164 bpm\"", c.heartPeak);
    }

    void ClipMenu::heartSource() {
        auto& c = config();
        switch ((HeartSource)c.heart) {
        case HeartSource::Bluetooth:
            heartDevice();
            break;
        case HeartSource::Pulsoid:
            input("Pulsoid token", "From pulsoid.net/ui/keys", c.heartToken, "Token", true);
            break;
        case HeartSource::Link:
            input("Link", "A number or JSON", c.heartLink, "https://...", false);
            break;
        case HeartSource::Osc:
            portRow();
            break;
        case HeartSource::File:
            heartFileRow();
            break;
        }
    }

    void ClipMenu::heartDevice() {
        devices("Device", "", config().heartDevice, recorder().heart.found(), "First found");
        m_live.push_back([this, seen = recorder().heart.found().size()]() mutable {
            size_t n = recorder().heart.found().size();
            if (n > seen) {
                seen = n;
                changed(true);
            }
        });
    }

    void ClipMenu::heartFileRow() {
        auto const& file = config().heartFile;
        auto r = row("File", file.empty() ? "None" : file.c_str(), 80);
        put(r, button("Choose", "folder", Look::Quiet, [this] {
                pickPath(false, [self = WeakRef(this)](std::string p) {
                    config().heartFile = p;
                    saveConfig();
                    if (auto s = self.lock())
                        if (s->m_tab == HeartRate)
                            s->showTab(HeartRate, true);
                });
            }));
    }

    void ClipMenu::portRow() {
        auto r = row("Port", "Send to 127.0.0.1. VRChat uses 9000 too.", 90, 34);
        auto t = TextInput::create(CCSize{80, 24}, "9000", "chatFont.fnt");
        t->setCommonFilter(CommonFilter::Uint);
        t->setMaxCharCount(5);
        t->setString(std::to_string(config().heartPort));
        t->setFocusCallback([this, t](TextInput::FocusState st) {
            if (st != TextInput::FocusState::Unfocused)
                return;
            int port = std::atoi(std::string(t->getString()).c_str());
            if (port > 0 && port < 65536) {
                config().heartPort = port;
                changed(false);
            }
        });
        put(r, t, 8);
    }
}
