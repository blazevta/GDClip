#include "Widgets.hpp"

using namespace geode::prelude;

namespace gdclip::ui {
    geode::Label* text(std::string s, float scale, ccColor3B color, bool title, CCPoint anchor) {
        auto l = geode::Label::create(std::move(s), title ? "bigFont.fnt" : "chatFont.fnt");
        l->setScale(scale);
        l->setColor(color);
        l->setAnchorPoint(anchor);
        return l;
    }

    NineSlice* box(CCSize size, ccColor3B color, GLubyte opacity) {
        auto b = NineSlice::create("box.png"_spr);
        b->setContentSize(size);
        b->setColor(color);
        b->setOpacity(opacity);
        return b;
    }

    CCSprite* icon(char const* name, float size, ccColor3B color) {
        auto s = CCSprite::create(Mod::get()->expandSpriteName(fmt::format("i-{}.png", name)).c_str());
        if (!s)
            return CCSprite::create();
        s->setScale(size / std::max(1.f, s->getContentHeight()));
        s->setColor(color);
        return s;
    }

    Button*
    button(std::string label, char const* iconName, Look look, std::function<void()> fn, float minWidth) {
        auto node = CCNode::create();
        auto color = look == Look::Solid ? ccColor3B{30, 14, 6} : col::Cream;
        auto l = text(std::move(label), .55f, color);
        float iconW = iconName ? 13.f : 0.f,
              w = std::max(minWidth, l->getScaledContentWidth() + iconW + 16.f);
        CCSize size{w, 19.f};
        node->setContentSize(size);
        auto bg = box(size, look == Look::Solid ? col::Ember : ccColor3B{62, 50, 55});
        bg->setPosition(size / 2);
        node->addChild(bg);
        float x = (w - l->getScaledContentWidth() - iconW) / 2;
        if (iconName) {
            auto i = icon(iconName, 9.f, color);
            i->setPosition({x + 4.5f, size.height / 2});
            node->addChild(i);
        }
        l->setPosition({x + iconW, size.height / 2});
        node->addChild(l);
        auto b = Button::createWithNode(node, [fn = std::move(fn)](Button*) { fn(); });
        return b;
    }

    Button* iconButton(char const* iconName, float size, ccColor3B color, std::function<void()> fn) {
        auto node = CCNode::create();
        node->setContentSize({size + 8, size + 8});
        auto i = icon(iconName, size, color);
        i->setPosition(node->getContentSize() / 2);
        node->addChild(i);
        return Button::createWithNode(node, [fn = std::move(fn)](Button*) { fn(); });
    }

    Meter* Meter::create(float width, float height) {
        auto m = new Meter();
        m->init();
        m->autorelease();
        m->setContentSize({width, height});
        m->setAnchorPoint({.5f, .5f});
        auto bg = box({width, height}, col::Well);
        bg->setPosition(m->getContentSize() / 2);
        m->addChild(bg);
        m->m_fill = box({height, height}, col::Good);
        m->m_fill->setAnchorPoint({0, .5f});
        m->m_fill->setPosition({0, height / 2});
        m->addChild(m->m_fill);
        m->set(0);
        return m;
    }

    void Meter::set(float v) {
        m_shown = std::max(std::clamp(v, 0.f, 1.f), m_shown * .85f);
        m_fill->setVisible(m_shown > .01f);
        m_fill->setContentSize(
            {std::max(getContentHeight(), getContentWidth() * m_shown), getContentHeight()}
        );
        m_fill->setColor(m_shown > .92f ? col::Bad : m_shown > .7f ? col::Ember : col::Good);
    }

    Picker* Picker::create(float width, std::vector<std::string> items, int index, Changed fn) {
        auto p = new Picker();
        p->init();
        p->autorelease();
        p->m_width = width;
        p->m_fn = std::move(fn);
        p->setContentSize({width, 19});
        p->setAnchorPoint({.5f, .5f});
        auto bg = box({width, 19}, col::Well);
        bg->setPosition(p->getContentSize() / 2);
        p->addChild(bg);
        auto right = iconButton("chevron", 7, col::Ember, [p] { p->step(1); });
        right->setPosition({width - 9, 9.5f});
        auto leftNode = CCNode::create();
        leftNode->setContentSize({15, 15});
        auto li = icon("chevron", 7, col::Ember);
        li->setFlipX(true);
        li->setPosition({7.5f, 7.5f});
        leftNode->addChild(li);
        auto left = Button::createWithNode(leftNode, [p](Button*) { p->step(-1); });
        left->setPosition({9, 9.5f});
        p->addChild(right);
        p->addChild(left);
        p->m_label = text("", .5f, col::Cream, false, {.5f, .5f});
        p->m_label->setPosition({width / 2, 9.5f});
        p->addChild(p->m_label);
        p->setItems(std::move(items), index);
        return p;
    }

    void Picker::setItems(std::vector<std::string> items, int index) {
        m_items = std::move(items);
        m_index = std::clamp(index, 0, std::max(0, (int)m_items.size() - 1));
        refresh();
    }

    void Picker::step(int by) {
        if (m_items.empty())
            return;
        m_index = (m_index + by + (int)m_items.size()) % (int)m_items.size();
        refresh();
        m_fn(m_index);
    }

    void Picker::refresh() {
        m_label->setText(m_items.empty() ? "-" : m_items[m_index]);
        m_label->setScale(.5f);
        float room = m_width - 34;
        if (m_label->getScaledContentWidth() > room)
            m_label->setScale(.5f * room / m_label->getScaledContentWidth());
    }
}
