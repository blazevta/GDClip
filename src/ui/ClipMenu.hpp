#pragma once
#include "Menu.hpp"
#include "Widgets.hpp"
#include <filesystem>

namespace gdclip::ui {
    enum Tab { Clips, When, Video, Vertical, Sound, Voice, Camera, HeartRate, Overlays, TabCount };

    struct ClipFiles;
    struct Preset;

    std::string percent(float v);
    std::string finePercent(float v);
    std::string wholePercent(float v);
    std::string seconds(float v);
    std::string fineSeconds(float v);
    void pickPath(bool folder, std::function<void(std::string)> fn);

    class ClipMenu : public geode::Popup {
    public:
        static ClipMenu* create();
        ~ClipMenu() override;
        void refreshClips();

    private:
        static constexpr float W = 400, H = 240, Rail = 90, Page = W - Rail - 26;
        using Format = std::string (*)(float);
        using Status = std::pair<std::string, cocos2d::ccColor3B>;

        bool init();
        void update(float) override;
        void drawRail();
        geode::Button* railTab(int i);
        void showTab(int tab, bool keepScroll = false);
        void refreshTab(int tab);
        void buildPage();
        void placeRows();
        void changed(bool rebuild);

        template <class F>
        void later(F fn) {
            geode::queueInMainThread([self = geode::WeakRef(this), fn = std::move(fn)] {
                if (auto menu = self.lock())
                    fn(*menu.data());
            });
        }

        cocos2d::CCNode* add(cocos2d::CCNode* n, float gap = 4);
        cocos2d::CCNode* row(char const* name, char const* note, float right = 130, float height = 0);
        void put(cocos2d::CCNode* r, cocos2d::CCNode* control, float fromRight = 10);
        void section(char const* name);
        void toggle(char const* name, char const* note, bool on, std::function<void(bool)> fn);
        void toggle(char const* name, char const* note, bool& value, bool rebuild = false);
        void slider(
            char const* name, char const* note, float value, float lo, float hi, float step, Format format,
            std::function<void(float)> set
        );
        void picker(
            char const* name, char const* note, std::vector<std::string> items, int index,
            std::function<void(int)> fn, float width = 124, bool rebuild = false
        );
        void devices(
            char const* name, char const* note, std::string& value, std::vector<Device> const& list,
            char const* automatic
        );
        void corner(char const* name, float& x, float& y);
        void
        input(char const* name, char const* note, std::string& value, char const* placeholder, bool secret);
        void meter(char const* name, std::function<float()> level);
        void status(std::function<Status()> fn);
        void editor(bool vertical = false);

        template <class T>
        void
        slider(char const* name, char const* note, T& value, float lo, float hi, float step, Format format) {
            slider(name, note, (float)value, lo, hi, step, format, [&value](float v) {
                value = (T)(std::is_integral_v<T> ? std::round(v) : v);
            });
        }

        template <class T>
        void options(
            char const* name, char const* note, T& value, std::vector<std::pair<std::string, T>> list,
            bool rebuild = false, float width = 124
        ) {
            std::vector<std::string> names;
            int index = 0;
            for (size_t i = 0; i < list.size(); ++i) {
                names.push_back(list[i].first);
                if (list[i].second == value)
                    index = (int)i;
            }
            picker(
                name, note, names, index, [&value, list](int i) { value = list[i].second; }, width, rebuild
            );
        }

        void clipsPage();
        void clipCard(std::filesystem::path const& path);
        void clipButtons(cocos2d::CCNode* card, ClipFiles const& clip, std::string const& level);
        void showProgress(bool on);
        void progressPage();

        void whenPage();
        void videoPage();
        void verticalPage();

        void soundPage();
        void voicePage();
        void tryButton(cocos2d::CCNode* holder);
        void listen(cocos2d::CCNode* holder, Ticks from);

        void webcamPage();
        void heartPage();
        void heartSource();
        void heartDevice();
        void heartFileRow();
        void portRow();

        void overlaysPage();
        void overlayRow(Item* i);
        void presetButtons();
        void addOverlay(Preset const& p);
        void open(Item* i);
        void removeOverlay(Item* i);
        void pickPicture(Item* i);
        void itemPage(Item& i);
        void itemButtons(Item& i);
        void pageSize(Item& i);

        int m_tab = -1;
        geode::ScrollLayer* m_scroll = nullptr;
        cocos2d::CCNode* m_rail = nullptr;
        geode::Label* m_heading = nullptr;
        std::vector<std::pair<cocos2d::CCNode*, float>> m_rows;
        std::vector<std::function<void()>> m_live;
        LayoutEditor* m_editor = nullptr;
        Item* m_item = nullptr;
        bool m_progress = false;
    };
}
