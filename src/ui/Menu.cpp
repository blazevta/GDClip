#include "ClipMenu.hpp"

using namespace geode::prelude;

namespace gdclip::ui {
    static ClipMenu* g_open = nullptr;

    ClipMenu* ClipMenu::create() {
        auto p = new ClipMenu();
        if (p->init()) {
            p->autorelease();
            return p;
        }
        delete p;
        return nullptr;
    }

    ClipMenu::~ClipMenu() {
        if (g_open == this)
            g_open = nullptr;
        recorder().setPreview(false);
    }

    void ClipMenu::refreshClips() {
        if (m_tab == Clips)
            showTab(Clips, true);
    }

    bool ClipMenu::init() {
        if (!Popup::init(W, H, "panel.png"_spr))
            return false;
        g_open = this;
        setID("menu"_spr);
        setCloseButtonSpr(icon("close", 11, col::Muted));
        m_closeBtn->updateAnchoredPosition(Anchor::TopRight, {-17, -18});

        auto rail = box({Rail, H - 12}, col::Rail);
        rail->setPosition({6 + Rail / 2, H / 2});
        m_mainLayer->addChild(rail);
        auto mark = CCSprite::create("flame.png"_spr);
        mark->setScale(19 / mark->getContentHeight());
        mark->setPosition({19, H - 22});
        m_mainLayer->addChild(mark);
        auto name = text("GDClip", .42f, col::Cream, true);
        name->setPosition({30, H - 22});
        m_mainLayer->addChild(name);
        auto by = text("made by blaze", .5f, col::Ember, false, {.5f, .5f});
        by->setPosition({6 + Rail / 2, 15});
        by->setID("credit");
        m_mainLayer->addChild(by);

        m_rail = CCNode::create();
        m_mainLayer->addChild(m_rail);
        m_heading = text("", .48f, col::Cream, true);
        m_heading->setPosition({Rail + 18, H - 21});
        m_mainLayer->addChild(m_heading);

        m_scroll = ScrollLayer::create(CCSize{Page + 4, H - 46});
        m_scroll->ignoreAnchorPointForPosition(false);
        m_scroll->setAnchorPoint({0, 0});
        m_scroll->setPosition({Rail + 16, 10});
        m_mainLayer->addChild(m_scroll);

        recorder().setPreview(true);
        scheduleUpdate();
        showTab(Clips);
        return true;
    }

    void ClipMenu::update(float) {
        for (auto& f : m_live)
            f();
    }

    void ClipMenu::drawRail() {
        m_rail->removeAllChildren();
        for (int i = 0; i < TabCount; ++i) {
            auto tab = railTab(i);
            tab->setPosition({6 + Rail / 2, H - 48 - i * 19.2f});
            m_rail->addChild(tab);
        }
    }

    Button* ClipMenu::railTab(int i) {
        static constexpr std::pair<char const*, char const*> tabs[] = {
            {"clips", "Clips"},       {"when", "When"},        {"video", "Video"},
            {"vertical", "Vertical"}, {"sound", "Sound"},      {"voice", "Voice AI"},
            {"webcam", "Webcam"},     {"heart", "Heart rate"}, {"overlays", "Overlays"}
        };
        auto [iconName, label] = tabs[i];
        bool on = i == m_tab;
        auto n = CCNode::create();
        CCSize size{Rail - 10, 18.5f};
        n->setContentSize(size);
        if (on) {
            auto bg = box(size, col::Row);
            bg->setPosition(size / 2);
            n->addChild(bg);
            auto tick = CCLayerColor::create({col::Ember.r, col::Ember.g, col::Ember.b, 255}, 2, 10);
            tick->setPosition({3, 4});
            n->addChild(tick);
        }
        auto ic = icon(iconName, 11, on ? col::Ember : col::Muted);
        ic->setPosition({16, 9.2f});
        n->addChild(ic);
        auto l = text(label, .6f, on ? col::Cream : col::Muted);
        l->setPosition({27, 9.2f});
        n->addChild(l);
        auto b = Button::createWithNode(n, [this, i](Button*) {
            if (i == m_tab && !m_item && !m_progress)
                return;
            later([i](ClipMenu& menu) {
                menu.m_item = nullptr;
                menu.m_progress = false;
                menu.showTab(i);
            });
        });
        b->setAnimationType(Button::AnimationType::None);
        b->setID(fmt::format("tab-{}", iconName));
        return b;
    }

    void ClipMenu::showTab(int tab, bool keepScroll) {
        float scroll = keepScroll ? m_scroll->m_contentLayer->getPositionY() +
                                        m_scroll->m_contentLayer->getContentHeight()
                                  : 0;
        m_tab = tab;
        m_live.clear();
        m_rows.clear();
        m_editor = nullptr;
        auto content = m_scroll->m_contentLayer;
        content->removeAllChildren();
        drawRail();
        static constexpr char const* titles[] = {"Your clips",     "When to clip", "Video",
                                                 "Vertical clips", "Sound",        "Voice AI",
                                                 "Webcam",         "Heart rate",   "Overlays"};
        m_heading->setText(m_item ? m_item->name : m_progress ? "Progress videos" : titles[tab]);
        buildPage();
        placeRows();
        float height = content->getContentHeight();
        if (keepScroll)
            content->setPositionY(std::clamp(scroll - height, m_scroll->getContentHeight() - height, 0.f));
        else
            m_scroll->scrollToTop();
        for (auto& f : m_live)
            f();
    }

    void ClipMenu::refreshTab(int tab) {
        later([tab](ClipMenu& menu) {
            if (menu.m_tab == tab)
                menu.showTab(tab, true);
        });
    }

    void ClipMenu::buildPage() {
        switch (m_tab) {
        case Clips:
            m_progress ? progressPage() : clipsPage();
            break;
        case When:
            whenPage();
            break;
        case Video:
            videoPage();
            break;
        case Vertical:
            verticalPage();
            break;
        case Sound:
            soundPage();
            break;
        case Voice:
            voicePage();
            break;
        case Camera:
            webcamPage();
            break;
        case HeartRate:
            heartPage();
            break;
        case Overlays:
            if (m_item)
                itemPage(*m_item);
            else
                overlaysPage();
            break;
        }
    }

    void ClipMenu::placeRows() {
        auto content = m_scroll->m_contentLayer;
        float total = 0, view = m_scroll->getContentHeight();
        for (auto& [n, gap] : m_rows)
            total += n->getContentHeight() + gap;
        float height = std::max(total, view), y = height;
        content->setContentSize({Page + 4, height});
        for (auto& [n, gap] : m_rows) {
            y -= n->getContentHeight();
            n->setPosition({0, y});
            content->addChild(n);
            y -= gap;
        }
    }

    void ClipMenu::changed(bool rebuild) {
        saveConfig();
        if (m_editor)
            m_editor->redraw();
        if (rebuild)
            refreshTab(m_tab);
    }

    void openMenu() {
        if (g_open)
            return;
        if (auto m = ClipMenu::create())
            m->show();
    }

    void clipsChanged() {
        if (g_open)
            g_open->refreshClips();
    }
}
