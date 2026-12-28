#include "Widgets.hpp"

using namespace geode::prelude;

namespace gdclip::ui {
    namespace {
        struct Step {
            char const* title;
            char const* body;
            char const* button;
            float seconds;
        };

        constexpr Step kSteps[] = {
            {"Talk normally",
             "Talk like you would in a level. You can read this if you want:\n\n"
             "\"Okay, I'm on attempt nine hundred and I keep dying to the same spike. If I get past the wave "
             "I think I've got it. No, no, no... why did I click there? Alright, one more try and then I'm "
             "done for today.\"",
             "Record", 16},
            {"Yell",
             "Scream like you just beat your hardest. If you skip the yelling it might mute you when you do "
             "it for real.",
             "Record", 7},
            {"Be quiet", "Don't talk or click. Leave on whatever you want muted, like the TV or a fan.",
             "Record", 14},
        };

        struct Work {
            std::atomic<float> progress{0};
            std::atomic<int> state{0};
            std::string error;
            std::shared_ptr<VoiceModel> model;
        };

        class VoiceTraining : public Popup {
        public:
            static VoiceTraining* create(std::function<void()> done) {
                auto p = new VoiceTraining();
                if (p->init(std::move(done))) {
                    p->autorelease();
                    return p;
                }
                delete p;
                return nullptr;
            }

        private:
            std::function<void()> m_done;
            int m_step = 0;
            Ticks m_from = 0;
            bool m_recording = false;
            std::vector<float> m_voice, m_room;
            std::shared_ptr<Work> m_work;
            CCNode* m_page = nullptr;
            Meter* m_meter = nullptr;
            geode::Label* m_time = nullptr;

            bool init(std::function<void()> done) {
                if (!Popup::init(330, 212, "panel.png"_spr))
                    return false;
                m_done = std::move(done);
                setCloseButtonSpr(icon("close", 11, col::Muted));
                m_closeBtn->updateAnchoredPosition(Anchor::TopRight, {-15, -15});
                scheduleUpdate();
                ask(0);
                return true;
            }

            void fresh() {
                if (m_page)
                    m_page->removeFromParent();
                m_page = CCNode::create();
                m_page->setContentSize(m_size);
                m_mainLayer->addChild(m_page);
                m_meter = nullptr;
                m_time = nullptr;
            }

            void ask(int step) {
                m_step = step;
                m_recording = false;
                fresh();
                auto const& s = kSteps[step];
                m_page->addChild(at(text(fmt::format("Step {} of 3", step + 1), .5f, col::Ember), {20, 188}));
                m_page->addChild(at(text(s.title, .55f, col::Cream, true), {20, 170}));
                auto body = text(s.body, .58f, {214, 198, 194}, false, {0, 1});
                body->setMaxWidth(290 / .58f);
                body->setPosition({20, 154});
                m_page->addChild(body);
                m_meter = Meter::create(290, 6);
                m_meter->setPosition({165, 48});
                m_page->addChild(m_meter);
                auto go = button(s.button, "voice", Look::Solid, [this] { record(); }, 100);
                go->setPosition({165, 25});
                go->setID("go");
                m_page->addChild(go);
                if (step == 2) {
                    auto skip = button("Skip", nullptr, Look::Quiet, [this] { train(); });
                    skip->setPosition({290, 25});
                    skip->setID("skip");
                    m_page->addChild(skip);
                }
            }

            static geode::Label* at(geode::Label* l, CCPoint p) {
                l->setPosition(p);
                return l;
            }

            void record() {
                if (!recorder().mic.ok()) {
                    FLAlertLayer::create(
                        "No mic", "Couldn't open your mic. Pick another one in <cy>Sound</c>.", "OK"
                    )
                        ->show();
                    return;
                }
                m_from = now() + secs(.4);
                m_recording = true;
                for (auto id : {"go", "skip"})
                    if (auto n = m_page->getChildByID(id))
                        n->removeFromParent();
                m_time = text("", .6f, col::Cream, false, {.5f, .5f});
                m_time->setPosition({165, 25});
                m_page->addChild(m_time);
            }

            void train() {
                fresh();
                m_page->addChild(at(text("Training", .55f, col::Cream, true), {20, 170}));
                auto body = text(
                    "Takes about 15 seconds. It runs on your PC and the recordings get deleted after.", .58f,
                    {214, 198, 194}, false, {0, 1}
                );
                body->setMaxWidth(290 / .58f);
                body->setPosition({20, 150});
                m_page->addChild(body);
                m_meter = Meter::create(290, 8);
                m_meter->setPosition({165, 60});
                m_page->addChild(m_meter);
                m_work = std::make_shared<Work>();
                std::thread([w = m_work, voice = std::move(m_voice), room = std::move(m_room)] {
                    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                    w->model = std::make_shared<VoiceModel>();
                    w->state = w->model->train(voice, room, w->progress, w->error) ? 1 : 2;
                }).detach();
            }

            void update(float) override {
                if (m_work) {
                    m_meter->set(m_work->progress * .9f);
                    if (!m_work->state)
                        return;
                    auto w = std::exchange(m_work, nullptr);
                    if (w->state == 1) {
                        setVoiceModel(w->model);
                        config().filter = (int)FilterMode::MyVoice;
                        saveConfig();
                        Notification::create("Voice trained", NotificationIcon::Success)->show();
                        if (m_done)
                            m_done();
                        onClose(nullptr);
                    } else {
                        FLAlertLayer::create("Didn't work", w->error, "OK")->show();
                        m_voice.clear();
                        m_room.clear();
                        ask(0);
                    }
                    return;
                }
                if (m_meter)
                    m_meter->set(std::sqrt(recorder().mic.level()));
                if (!m_recording)
                    return;
                float total = kSteps[m_step].seconds, left = total - (float)(now() - m_from) / kSecond;
                m_time->setText(fmt::format("Recording... {:.0f}", std::ceil(std::clamp(left, 0.f, total))));
                if (left > -.15f)
                    return;
                m_recording = false;
                auto take = recorder().mic.ring().read(m_from, (int64_t)(total * 48000));
                auto& into = m_step == 2 ? m_room : m_voice;
                into.insert(into.end(), take.begin(), take.end());
                if (m_step < 2)
                    ask(m_step + 1);
                else
                    train();
            }
        };
    }

    void openVoiceTraining(std::function<void()> done) {
        if (auto p = VoiceTraining::create(std::move(done)))
            p->show();
    }
}
