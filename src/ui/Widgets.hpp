#pragma once
#include "../Settings.hpp"
#include "../core/Overlay.hpp"
#include <Geode/Geode.hpp>
#include <Geode/ui/Button.hpp>
#include <Geode/ui/Label.hpp>
#include <Geode/ui/NineSlice.hpp>
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/ScrollLayer.hpp>
#include <Geode/ui/SliderNode.hpp>
#include <Geode/ui/TextInput.hpp>
#include <Geode/ui/Toggler.hpp>

namespace gdclip::ui {
    namespace col {
        constexpr cocos2d::ccColor3B Ember{255, 122, 38}, Cream{255, 236, 214}, Muted{168, 150, 150},
            Rail{17, 13, 16}, Row{36, 29, 33}, Well{14, 10, 13}, Bad{255, 92, 84}, Good{140, 214, 120};
    }

    geode::Label* text(
        std::string s, float scale, cocos2d::ccColor3B color, bool title = false,
        cocos2d::CCPoint anchor = {0.f, .5f}
    );
    geode::NineSlice* box(cocos2d::CCSize size, cocos2d::ccColor3B color, GLubyte opacity = 255);
    cocos2d::CCSprite* icon(char const* name, float size, cocos2d::ccColor3B color);

    enum class Look { Solid, Quiet };
    geode::Button*
    button(std::string label, char const* iconName, Look look, std::function<void()> fn, float minWidth = 0);
    geode::Button*
    iconButton(char const* iconName, float size, cocos2d::ccColor3B color, std::function<void()> fn);

    class Meter : public cocos2d::CCNode {
    public:
        static Meter* create(float width, float height);
        void set(float v);

    private:
        geode::NineSlice* m_fill = nullptr;
        float m_shown = 0;
    };

    class Picker : public cocos2d::CCNode {
    public:
        using Changed = std::function<void(int)>;
        static Picker* create(float width, std::vector<std::string> items, int index, Changed fn);
        void setItems(std::vector<std::string> items, int index);

    private:
        void step(int by);
        void refresh();
        std::vector<std::string> m_items;
        int m_index = 0;
        float m_width = 0;
        Changed m_fn;
        geode::Label* m_label = nullptr;
    };

    class LayoutEditor : public cocos2d::CCNode, public cocos2d::CCTouchDelegate {
    public:
        static LayoutEditor* create(float width, bool vertical = false);
        ~LayoutEditor() override;
        void redraw();

    private:
        bool init(float width, bool vertical);
        Config view() const;
        void drawCamera(Config const& c);
        void drawHeart(Config const& c);
        void drawItems(Config const& c);
        void drawLevelCard(Config const& c);
        void showCanvas();
        bool grab(int what, Box b, float x, float y);
        float* spot(float*& y);
        Box boxNow();
        void onEnter() override;
        void onExit() override;
        void update(float dt) override;
        bool ccTouchBegan(cocos2d::CCTouch* t, cocos2d::CCEvent*) override;
        void ccTouchMoved(cocos2d::CCTouch* t, cocos2d::CCEvent*) override;
        void ccTouchEnded(cocos2d::CCTouch* t, cocos2d::CCEvent*) override;

        void ccTouchCancelled(cocos2d::CCTouch* t, cocos2d::CCEvent* e) override {
            ccTouchEnded(t, e);
        }
        struct Impl;
        std::unique_ptr<Impl> m;
    };

    void openVoiceTraining(std::function<void()> done);
}
