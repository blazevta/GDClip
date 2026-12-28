#include "ClipMenu.hpp"
#include <shobjidl.h>

using namespace geode::prelude;

namespace gdclip::ui {
    std::string percent(float v) {
        return fmt::format("{:.0f}%", v * 100);
    }

    std::string finePercent(float v) {
        return fmt::format("{:.1f}%", v * 100);
    }

    std::string wholePercent(float v) {
        return fmt::format("{:.0f}%", v);
    }

    std::string seconds(float v) {
        return fmt::format("{:.0f}s", v);
    }

    std::string fineSeconds(float v) {
        return fmt::format("{:.1f}s", v);
    }

    void pickPath(bool folder, std::function<void(std::string)> fn) {
        std::thread([folder, fn = std::move(fn)] {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            IFileOpenDialog* dlg = nullptr;
            if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&dlg)))) {
                if (folder)
                    dlg->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
                IShellItem* item = nullptr;
                if (SUCCEEDED(dlg->Show(nullptr)) && SUCCEEDED(dlg->GetResult(&item))) {
                    PWSTR path = nullptr;
                    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                        queueInMainThread([fn, p = narrow(path)] { fn(p); });
                        CoTaskMemFree(path);
                    }
                    item->Release();
                }
                dlg->Release();
            }
            CoUninitialize();
        }).detach();
    }

    CCNode* ClipMenu::add(CCNode* n, float gap) {
        m_rows.push_back({n, gap});
        return n;
    }

    CCNode* ClipMenu::row(char const* name, char const* note, float right, float height) {
        auto n = CCNode::create();
        auto title = text(name, .62f, col::Cream);
        geode::Label* sub = nullptr;
        float h = 27;
        if (note && *note) {
            sub = text(note, .47f, col::Muted, false, {0, 1});
            sub->setMaxWidth((Page - right - 18) / .47f);
            h = std::max(h, 22 + sub->getScaledContentHeight());
        }
        h = std::max(h, height);
        n->setContentSize({Page, h});
        auto bg = box({Page, h}, col::Row);
        bg->setPosition({Page / 2, h / 2});
        n->addChild(bg);
        title->setPosition({10, sub ? h - 11 : h / 2});
        n->addChild(title);
        if (sub) {
            sub->setPosition({10, h - 18});
            n->addChild(sub);
        }
        return add(n);
    }

    void ClipMenu::put(CCNode* r, CCNode* control, float fromRight) {
        control->ignoreAnchorPointForPosition(false);
        control->setAnchorPoint({.5f, .5f});
        control->setPosition(
            {Page - fromRight - control->getScaledContentWidth() / 2, r->getContentHeight() / 2}
        );
        r->addChild(control);
    }

    void ClipMenu::section(char const* name) {
        auto n = CCNode::create();
        n->setContentSize({Page, 17});
        auto l = text(name, .55f, col::Ember);
        l->setPosition({4, 6});
        n->addChild(l);
        add(n, 2);
    }

    void ClipMenu::toggle(char const* name, char const* note, bool on, std::function<void(bool)> fn) {
        auto r = row(name, note, 50);
        auto t = Toggler::createWithSprites(
            "toggle-off.png"_spr, "toggle-on.png"_spr, .85f, [fn = std::move(fn)](Toggler*, bool v) { fn(v); }
        );
        t->setToggled(on);
        t->setID(name);
        put(r, t);
    }

    void ClipMenu::toggle(char const* name, char const* note, bool& value, bool rebuild) {
        toggle(name, note, value, [this, &value, rebuild](bool on) {
            value = on;
            changed(rebuild);
        });
    }

    void ClipMenu::slider(
        char const* name, char const* note, float value, float lo, float hi, float step, Format format,
        std::function<void(float)> set
    ) {
        auto r = row(name, note, 160);
        auto label = text(format(value), .55f, col::Cream, false, {1, .5f});
        label->setPosition({Page - 116, r->getContentHeight() / 2});
        r->addChild(label);
        auto thumb = CCSprite::create("thumb.png"_spr), held = CCSprite::create("thumb.png"_spr);
        thumb->setScale(.8f);
        auto s = SliderNode::createCustom(
            thumb, held, NineSlice::create("groove.png"_spr), Mod::get()->expandSpriteName("bar.png"),
            nullptr, {1.5f, 1.5f}
        );
        s->setContentSize({94, 6});
        s->setMin(lo);
        s->setMax(hi);
        s->setSnapStep(step);
        s->setValue(value);
        s->setSlideCallback([this, label, format, step, lo, set](SliderNode*, float v) {
            v = lo + std::round((v - lo) / step) * step;
            set(v);
            label->setText(format(v));
            if (m_editor)
                m_editor->redraw();
        });
        s->setReleaseCallback([this](SliderNode*, float) { changed(false); });
        s->setID(name);
        put(r, s, 13);
    }

    void ClipMenu::picker(
        char const* name, char const* note, std::vector<std::string> items, int index,
        std::function<void(int)> fn, float width, bool rebuild
    ) {
        auto r = row(name, note, width + 6);
        auto p = Picker::create(width, std::move(items), index, [this, fn = std::move(fn), rebuild](int i) {
            fn(i);
            changed(rebuild);
        });
        p->setID(name);
        put(r, p);
    }

    void ClipMenu::devices(
        char const* name, char const* note, std::string& value, std::vector<Device> const& list,
        char const* automatic
    ) {
        std::vector<std::pair<std::string, std::string>> items{{automatic, ""}};
        bool known = value.empty();
        for (auto& d : list) {
            items.push_back({d.name, d.id});
            known |= d.id == value;
        }
        if (!known)
            items.push_back({"Not plugged in", value});
        options(name, note, value, std::move(items), false, 176);
    }

    void ClipMenu::corner(char const* name, float& x, float& y) {
        auto step = [](float v) {
            return v == 0 ? 0 : v == .5f ? 1 : v == 1 ? 2 : -1;
        };
        int index = step(x) < 0 || step(y) < 0 ? 9 : step(x) + 3 * step(y);
        picker(
            name, "",
            {"Top left", "Top middle", "Top right", "Middle left", "Center", "Middle right", "Bottom left",
             "Bottom middle", "Bottom right", "Custom"},
            index, [&x, &y](int i) {
                if (i < 9) {
                    x = (i % 3) * .5f;
                    y = (i / 3) * .5f;
                }
            }
        );
    }

    void ClipMenu::input(
        char const* name, char const* note, std::string& value, char const* placeholder, bool secret
    ) {
        auto r = row(name, note, 160, 34);
        auto t = TextInput::create(CCSize{150, 24}, placeholder, "chatFont.fnt");
        t->setCommonFilter(CommonFilter::Any);
        t->setMaxCharCount(300);
        t->setPasswordMode(secret);
        t->setFontScale(.7f);
        t->setString(value);
        t->setCallback([&value](std::string const& s) { value = s; });
        t->setFocusCallback([this](TextInput::FocusState st) {
            if (st == TextInput::FocusState::Unfocused)
                changed(false);
        });
        put(r, t, 8);
    }

    void ClipMenu::meter(char const* name, std::function<float()> level) {
        auto m = Meter::create(176, 6);
        put(row(name, "", 190), m, 12);
        m_live.push_back([m, level] { m->set(std::sqrt(level())); });
    }

    void ClipMenu::status(std::function<Status()> fn) {
        auto n = CCNode::create();
        n->setContentSize({Page, 14});
        auto l = text("", .52f, col::Muted);
        l->setPosition({4, 7});
        n->addChild(l);
        m_live.push_back([l, fn] {
            auto [s, c] = fn();
            if (std::string(l->getString()) != s)
                l->setText(s);
            l->setColor(c);
        });
        add(n);
    }

    void ClipMenu::editor(bool vertical) {
        auto n = CCNode::create();
        m_editor = LayoutEditor::create(vertical ? 98 : 216, vertical);
        n->setContentSize({Page, m_editor->getContentHeight() + 18});
        m_editor->setPosition({Page / 2, n->getContentHeight() - m_editor->getContentHeight() / 2 - 1});
        n->addChild(m_editor);
        auto l = text("Drag stuff to move it", .5f, col::Muted, false, {.5f, .5f});
        l->setPosition({Page / 2, 7});
        n->addChild(l);
        add(n);
    }
}
