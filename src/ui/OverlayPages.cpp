#include "ClipMenu.hpp"

using namespace geode::prelude;

namespace gdclip::ui {
    struct Preset {
        char const* label;
        ItemType type;
        char const* content;
        float size, x, y;
        int color, font;
        bool background;
    };

    static std::vector<Preset> const& presets() {
        using enum ItemType;
        static std::vector<Preset> const p{
            {"Web page", Browser, "", .4f, .5f, .5f, 0, 0, false},
            {"Picture or GIF", ItemType::Image, "", .25f, .5f, .5f, 0, 0, false},
            {"Custom text", Text, "GG", .1f, .5f, .5f, 0, 0, false},
            {"Attempt count", Text, "Attempt {attempt}", .07f, 0, 0, 0, 0, true},
            {"Percent", Text, "{percent}%", .13f, .5f, 0, 0, 1, false},
            {"Best percent", Text, "Best {best}%", .07f, 1, 0, 1, 0, true},
            {"Progress bar", Progress, "", .035f, .5f, 0, 1, 0, true},
            {"Level name", Text, "{level}\\nby {creator}", .065f, .5f, 1, 0, 0, true},
            {"Run timer", Text, "{run}", .08f, 1, 0, 0, 3, true},
            {"Session timer", Text, "Session {session}", .06f, 1, 1, 0, 0, true},
            {"Click keys", Clicks, "", .13f, 0, 1, 1, 0, true},
            {"CPS", Text, "{cps} CPS", .07f, 0, 1, 0, 0, true},
            {"Click count", Text, "{clicks} clicks", .07f, 0, 1, 0, 0, true},
            {"Death count", Text, "{deaths} deaths", .07f, 0, 0, 2, 0, true},
            {"FPS", Text, "{fps} FPS", .06f, 1, 0, 4, 3, true},
            {"Voice bars", Voice, "", .1f, 0, 1, 1, 0, true},
            {"Heart rate text", Text, "{bpm} bpm", .08f, 0, 1, 2, 0, true},
            {"Clock", Text, "{clock}", .06f, 1, 1, 0, 3, true},
        };
        return p;
    }

    static char const* itemIcon(Item const& i) {
        switch ((ItemType)i.type) {
        case ItemType::Browser:
            return "globe";
        case ItemType::Image:
            return "picture";
        case ItemType::Progress:
            return "progress";
        case ItemType::Clicks:
            return "click";
        case ItemType::Voice:
            return "voice";
        default:
            return "type";
        }
    }

    void ClipMenu::overlaysPage() {
        auto& c = config();
        editor();
        section("Level card");
        toggle("Level card", "Name, difficulty and attempts at the start of a clip", c.card, true);
        if (c.card) {
            corner("Position", c.cardX, c.cardY);
            slider("Size", "", c.cardSize, .08f, .3f, .01f, percent);
            slider("Stays for", "", c.cardSeconds, 1, 10, .5f, fineSeconds);
        }
        if (!c.items.empty())
            section("Overlays");
        for (auto& item : c.items)
            overlayRow(&item);
        section("Add");
        presetButtons();
    }

    void ClipMenu::overlayRow(Item* i) {
        auto n = CCNode::create();
        n->setContentSize({Page, 27});
        auto bg = box({Page, 27}, col::Row);
        bg->setPosition({Page / 2, 13.5f});
        n->addChild(bg);
        auto ic = icon(itemIcon(*i), 11, col::Ember);
        ic->setPosition({17, 13.5f});
        n->addChild(ic);
        auto l = text(i->name, .62f, col::Cream);
        if (l->getScaledContentWidth() > 150)
            l->setScale(.62f * 150 / l->getScaledContentWidth());
        l->setPosition({31, 13.5f});
        n->addChild(l);
        auto edit = button("Edit", nullptr, Look::Quiet, [this, i] { open(i); });
        edit->setPosition({Page - 28, 13.5f});
        n->addChild(edit);
        auto t = Toggler::createWithSprites(
            "toggle-off.png"_spr, "toggle-on.png"_spr, .85f, [this, i](Toggler*, bool on) {
                i->on = on;
                changed(false);
            }
        );
        t->setToggled(i->on);
        t->setPosition({Page - 70, 13.5f});
        n->addChild(t);
        add(n);
    }

    void ClipMenu::presetButtons() {
        constexpr int Columns = 3;
        float gap = 4, w = (Page - gap * (Columns - 1)) / Columns;
        CCNode* line = nullptr;
        for (size_t k = 0; k < presets().size(); ++k) {
            if (k % Columns == 0) {
                line = CCNode::create();
                line->setContentSize({Page, 19});
                add(line);
            }
            auto const& p = presets()[k];
            auto b =
                button(p.label, "plus", k < 3 ? Look::Solid : Look::Quiet, [this, &p] { addOverlay(p); }, w);
            b->setPosition({w / 2 + (k % Columns) * (w + gap), 9.5f});
            line->addChild(b);
        }
    }

    void ClipMenu::addOverlay(Preset const& p) {
        auto& list = config().items;
        Item i;
        i.type = (int)p.type;
        i.name = p.label;
        i.content = p.content;
        i.size = p.size;
        i.x = p.x;
        i.y = p.y;
        i.color = p.color;
        i.font = p.font;
        i.background = p.background;
        list.push_back(i);
        saveConfig();
        open(&list.back());
        if (p.type == ItemType::Image)
            pickPicture(&list.back());
    }

    void ClipMenu::open(Item* i) {
        later([i](ClipMenu& menu) {
            menu.m_item = i;
            menu.showTab(Overlays);
        });
    }

    void ClipMenu::removeOverlay(Item* i) {
        later([i](ClipMenu& menu) {
            menu.m_item = nullptr;
            config().items.remove_if([i](Item& x) { return &x == i; });
            saveConfig();
            menu.showTab(Overlays);
        });
    }

    void ClipMenu::pickPicture(Item* i) {
        pickPath(false, [self = WeakRef(this), i](std::string p) {
            auto& items = config().items;
            if (std::none_of(items.begin(), items.end(), [i](Item& x) { return &x == i; }))
                return;
            i->content = p;
            saveConfig();
            if (auto s = self.lock())
                if (s->m_item == i)
                    s->showTab(Overlays, true);
        });
    }

    void ClipMenu::itemPage(Item& i) {
        auto type = (ItemType)i.type;
        itemButtons(i);
        editor();

        if (type == ItemType::Text) {
            input(
                "Text",
                "{attempt} {percent} {best} {level} {creator} {deaths} {clicks} {cps} {fps} {bpm} "
                "{peak} {run} {session} {clock} {date}\nNew line: \\n",
                i.content, "Text", false
            );
            std::vector<std::pair<std::string, int>> fonts;
            for (auto& f : overlayFonts())
                fonts.push_back({f, (int)fonts.size()});
            options<int>("Font", "", i.font, fonts);
        } else if (type == ItemType::Browser) {
            input("Link", "Works like a browser source in OBS", i.content, "https://...", false);
            status([] {
                auto s = recorder().browser.status();
                return std::pair{s.empty() ? std::string("No link") : s, col::Muted};
            });
            pageSize(i);
        } else if (type == ItemType::Image) {
            auto r = row("File", i.content.empty() ? "PNG, JPG, BMP or GIF" : i.content.c_str(), 80);
            put(r, button("Choose", "folder", Look::Quiet, [this, p = &i] { pickPicture(p); }));
        }
        slider("Size", "", i.size, .02f, 1, .005f, finePercent);
        corner("Position", i.x, i.y);
        if (type != ItemType::Browser && type != ItemType::Image) {
            std::vector<std::pair<std::string, int>> colors;
            for (auto& k : overlayColors())
                colors.push_back({k.name, (int)colors.size()});
            options<int>("Color", "", i.color, colors);
        }
        if (type == ItemType::Text || type == ItemType::Progress || type == ItemType::Voice)
            toggle("Background", "", i.background);
        slider("Opacity", "", i.opacity, .1f, 1, .05f, percent);
    }

    void ClipMenu::itemButtons(Item& i) {
        auto bar = CCNode::create();
        bar->setContentSize({Page, 20});
        auto back = button("Back", nullptr, Look::Quiet, [this] { open(nullptr); });
        back->setPosition({back->getScaledContentWidth() / 2, 10});
        bar->addChild(back);
        auto del = button("Remove", "trash", Look::Quiet, [this, p = &i] { removeOverlay(p); });
        del->setPosition({Page - del->getScaledContentWidth() / 2, 10});
        bar->addChild(del);
        auto front = button("Bring to front", nullptr, Look::Quiet, [this, p = &i] {
            auto& items = config().items;
            auto it = std::find_if(items.begin(), items.end(), [p](Item& x) { return &x == p; });
            items.splice(items.end(), items, it);
            changed(false);
        });
        front->setPosition(
            {Page - del->getScaledContentWidth() - 6 - front->getScaledContentWidth() / 2, 10}
        );
        bar->addChild(front);
        add(bar);
    }

    void ClipMenu::pageSize(Item& i) {
        struct Size {
            char const* name;
            int w, h;
        };

        static constexpr Size sizes[] = {
            {"Box, 800 x 600", 800, 600},      {"Chat, 400 x 600", 400, 600},
            {"Square, 600 x 600", 600, 600},   {"Strip, 800 x 200", 800, 200},
            {"Screen, 1280 x 720", 1280, 720}, {"Screen, 1920 x 1080", 1920, 1080}
        };
        std::vector<std::string> names;
        int index = 0;
        for (auto& z : sizes) {
            if (z.w == i.pageWidth && z.h == i.pageHeight)
                index = (int)names.size();
            names.push_back(z.name);
        }
        picker("Page size", "", names, index, [&i](int k) {
            i.pageWidth = sizes[k].w;
            i.pageHeight = sizes[k].h;
        });
    }
}
