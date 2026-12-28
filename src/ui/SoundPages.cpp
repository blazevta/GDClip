#include "ClipMenu.hpp"
#include <mmsystem.h>

using namespace geode::prelude;

namespace gdclip::ui {
    void ClipMenu::soundPage() {
        auto& c = config();
        section("Microphone");
        toggle("Record mic", "", c.mic, true);
        if (c.mic) {
            devices("Mic", "", c.micId, Mic::list(), "Windows default");
            meter("Level", [] { return recorder().mic.level(); });
            slider("Mic volume", "", c.micVolume, 0, 3, .05f, percent);
            slider("Mic offset", "If your voice is out of sync", c.micOffsetMs, -300, 300, 10, [](float v) {
                return fmt::format("{:+.0f} ms", v);
            });
            toggle("Louder clicks", "", c.boostClicks, true);
            if (c.boostClicks)
                slider("Click volume", "", c.clickBoost, 1.1f, 3, .1f, percent);
        }
        section("Game");
        toggle("Record game sound", "", c.gameAudio, true);
        if (c.gameAudio)
            slider("Game volume", "", c.gameVolume, 0, 2, .05f, percent);
        section("Discord");
        toggle("Record Discord", "Records everyone in the call, so let them know", c.discord, true);
        if (c.discord) {
            status([]() -> Status {
                auto& d = recorder().discord;
                if (d.ok())
                    return {"Connected", col::Good};
                return {d.found() ? "Couldn't record Discord" : "Discord isn't open", col::Ember};
            });
            meter("Call level", [] { return recorder().discord.level(); });
            slider("Discord volume", "", c.discordVolume, 0, 2, .05f, percent);
        }
        section("Editing");
        toggle(
            "Separate audio tracks", "Track 1 has everything, then game, mic and Discord", c.separateTracks,
            true
        );
        if (c.separateTracks && c.discord)
            toggle("Discord in track 1", "Off keeps it only on its own track", c.discordInMix);
    }

    void ClipMenu::voicePage() {
        auto& c = config();
        options<int>(
            "Filter", "", c.filter,
            {{"Only my voice", (int)FilterMode::MyVoice},
             {"Background noise", (int)FilterMode::Noise},
             {"Off", (int)FilterMode::Off}},
            true
        );
        if (c.filter == (int)FilterMode::MyVoice) {
            bool ready = (bool)voiceModel();
            auto r =
                row(ready ? "Voice trained" : "Train your voice",
                    ready ? "Redo it if you get a new mic" : "Takes about a minute", 100);
            put(r, button(ready ? "Redo" : "Start", "voice", ready ? Look::Quiet : Look::Solid, [this] {
                    openVoiceTraining([self = WeakRef(this)] {
                        if (auto s = self.lock())
                            s->showTab(Voice, true);
                    });
                }));
            if (ready)
                slider("Strictness", "Too high can cut you off", c.strictness, 0, 1, .05f, percent);
        }
        if (c.filter != (int)FilterMode::Off) {
            toggle("Keep click sounds", "", c.keepClicks);
            auto r = row("Test", "5 seconds", 90);
            auto holder = CCNode::create();
            holder->setContentSize({80, 19});
            holder->setAnchorPoint({.5f, .5f});
            put(r, holder);
            tryButton(holder);
        }
    }

    static void playSound(std::vector<float> const& pcm, float volume) {
        struct {
            char riff[4]{'R', 'I', 'F', 'F'};
            uint32_t size;
            char wave[8]{'W', 'A', 'V', 'E', 'f', 'm', 't', ' '};
            uint32_t formatSize = 16;
            uint16_t format = WAVE_FORMAT_PCM, channels = 1;
            uint32_t rate = 48000, bytesPerSecond = 96000;
            uint16_t align = 2, bits = 16;
            char name[4]{'d', 'a', 't', 'a'};
            uint32_t bytes;
        } header;

        header.bytes = (uint32_t)pcm.size() * 2;
        header.size = header.bytes + sizeof header - 8;
        std::vector<uint8_t> wav(sizeof header + header.bytes);
        memcpy(wav.data(), &header, sizeof header);
        auto* out = (int16_t*)(wav.data() + sizeof header);
        for (size_t i = 0; i < pcm.size(); ++i)
            out[i] = (int16_t)(std::clamp(pcm[i] * volume, -1.f, 1.f) * 32767);
        PlaySoundW((LPCWSTR)wav.data(), nullptr, SND_MEMORY | SND_SYNC | SND_NODEFAULT);
    }

    void ClipMenu::tryButton(CCNode* holder) {
        auto b = button(
            "Listen", "play", Look::Quiet,
            [this, holder] {
                if (!recorder().mic.ok()) {
                    FLAlertLayer::create(
                        "No mic", "Couldn't open your mic. Pick another one in <cy>Sound</c>.", "OK"
                    )
                        ->show();
                    return;
                }
                later([h = WeakRef(holder), from = now() + secs(.3)](ClipMenu& menu) {
                    if (auto node = h.lock())
                        menu.listen(node, from);
                });
            },
            72
        );
        b->setPosition(holder->getContentSize() / 2);
        holder->addChild(b);
    }

    void ClipMenu::listen(CCNode* holder, Ticks from) {
        enum { Talking, Playing, Done };

        holder->removeAllChildren();
        auto l = text("", .55f, col::Ember, false, {.5f, .5f});
        l->setPosition(holder->getContentSize() / 2);
        holder->addChild(l);
        auto state = std::make_shared<std::atomic<int>>(Talking);
        m_live.push_back([this, l, from, state] {
            double t = (double)(now() - from) / kSecond;
            if (t < 5.2) {
                l->setText(fmt::format("Talk... {:.0f}", std::ceil(std::clamp(5 - t, 0.0, 5.0))));
                return;
            }
            if (*state == Talking) {
                *state = Playing;
                l->setText("Playing");
                auto raw = recorder().mic.ring().read(from, 48000 * 5);
                std::thread([raw, state, cfg = config(), model = voiceModel()] {
                    static VoiceModel const none;
                    playSound(filterVoice(raw, 0, {}, cfg, model ? *model : none), cfg.micVolume);
                    *state = Done;
                }).detach();
            } else if (*state == Done) {
                *state = Playing;
                changed(true);
            }
        });
    }
}
