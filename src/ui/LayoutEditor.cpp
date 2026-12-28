#include "Widgets.hpp"
#include "../Capture.hpp"
#include "../core/Card.hpp"
#include "../core/Vertical.hpp"

using namespace geode::prelude;

namespace gdclip::ui {
    struct LayoutEditor::Impl {
        static constexpr int W = capture::ShotW, H = capture::ShotH;
        bool vertical = false;
        int w = W, h = H;
        float unused = 0;
        Overlay overlay;
        std::vector<uint8_t> background, canvas;
        Image placeholder;
        CCSprite* sprite = nullptr;
        float sinceDraw = 1;

        enum What { None, Cam, HeartRate, Thing, Game, Card } dragging = None;

        Item* item = nullptr;
        std::vector<std::pair<Item*, Box>> boxes;
        CCPoint grab;
        float camAspect = 16.f / 9;
        Box card{};
    };

    static std::vector<uint8_t> fakeLevel() {
        constexpr int W = capture::ShotW, H = capture::ShotH;
        std::vector<uint8_t> out(W * H * 4);
        auto put = [&](int x, int y, int r, int g, int b) {
            if (x < 0 || y < 0 || x >= W || y >= H)
                return;
            uint8_t* p = &out[(y * W + x) * 4];
            p[0] = (uint8_t)b;
            p[1] = (uint8_t)g;
            p[2] = (uint8_t)r;
            p[3] = 255;
        };
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                float t = (float)y / H;
                bool seam = (x / 60 + y / 60) % 2;
                put(x, y, (int)(70 - 34 * t) + seam * 5, (int)(38 - 16 * t) + seam * 3,
                    (int)(66 - 24 * t) + seam * 5);
                if (y > 208)
                    put(x, y, 34 + (x % 60 < 2 ? 10 : 0), 20, 34);
                if (y == 208 || y == 209)
                    put(x, y, 255, 236, 214);
            }
        auto block = [&](int bx, int by, int s, bool player) {
            for (int y = 0; y < s; ++y)
                for (int x = 0; x < s; ++x) {
                    bool edge = x < 2 || y < 2 || x >= s - 2 || y >= s - 2;
                    bool eye = player &&
                               ((y > s / 4 && y < s / 2 && (abs(x - s / 3) < 3 || abs(x - s * 2 / 3) < 3)) ||
                                (y > s * 5 / 8 && y < s * 3 / 4 && x > s / 4 && x < s * 3 / 4));
                    if (edge)
                        put(bx + x, by + y, 255, 236, 214);
                    else if (eye)
                        put(bx + x, by + y, 60, 20, 12);
                    else if (player)
                        put(bx + x, by + y, 255, 122, 38);
                    else
                        put(bx + x, by + y, 26, 16, 28);
                }
        };
        block(160, 178, 30, true);
        block(330, 178, 30, false);
        block(360, 178, 30, false);
        block(360, 148, 30, false);
        for (int y = 0; y < 30; ++y)
            for (int x = -y / 2; x <= y / 2; ++x) {
                bool edge = std::abs(std::abs(x) - y / 2) < 2 || y > 27;
                if (edge)
                    put(265 + x, 178 + y, 255, 236, 214);
                else
                    put(265 + x, 178 + y, 26, 16, 28);
            }
        return out;
    }

    static Image fakeCamera() {
        Image ph;
        ph.width = 320;
        ph.height = 180;
        ph.bgra.resize(ph.width * ph.height * 4);
        for (int y = 0; y < ph.height; ++y)
            for (int x = 0; x < ph.width; ++x) {
                float hx = (x - 160) / 34.f, hy = (y - 74) / 38.f, sx = (x - 160) / 78.f,
                      sy = (y - 186) / 62.f;
                bool body = hx * hx + hy * hy < 1 || sx * sx + sy * sy < 1;
                uint8_t* p = &ph.bgra[(y * ph.width + x) * 4];
                p[0] = body ? 120 : 62;
                p[1] = body ? 108 : 52;
                p[2] = body ? 112 : 56;
                p[3] = 255;
            }
        return ph;
    }

    LayoutEditor* LayoutEditor::create(float width, bool vertical) {
        auto e = new LayoutEditor();
        if (e->init(width, vertical)) {
            e->autorelease();
            return e;
        }
        delete e;
        return nullptr;
    }

    LayoutEditor::~LayoutEditor() = default;

    bool LayoutEditor::init(float width, bool vertical) {
        if (!CCNode::init())
            return false;
        m = std::make_unique<Impl>();
        m->vertical = vertical;
        if (vertical)
            std::swap(m->w, m->h);
        setContentSize({width, width * m->h / m->w});
        setAnchorPoint({.5f, .5f});

        m->background = capture::lastShot().empty() ? fakeLevel() : capture::lastShot();
        m->placeholder = fakeCamera();
        m->sprite = CCSprite::create();
        m->sprite->setPosition(getContentSize() / 2);
        addChild(m->sprite);
        auto frame = NineSlice::create("frame.png"_spr);
        frame->setContentSize(getContentSize() + CCSize{2, 2});
        frame->setPosition(getContentSize() / 2);
        frame->setColor({92, 74, 78});
        addChild(frame);
        redraw();
        scheduleUpdate();
        return true;
    }

    Config LayoutEditor::view() const {
        return m->vertical ? verticalConfig(config()) : config();
    }

    void LayoutEditor::redraw() {
        Config const c = view();
        if (m->vertical) {
            m->canvas.resize(m->w * m->h * 4);
            drawVertical(m->canvas.data(), m->w, m->h, m->background.data(), Impl::W, Impl::H, c);
        } else
            m->canvas = m->background;
        if (c.cam)
            drawCamera(c);
        if (c.heart != (int)HeartSource::Off)
            drawHeart(c);
        drawItems(c);
        if (c.card)
            drawLevelCard(c);
        showCanvas();
        m->sinceDraw = 0;
    }

    void LayoutEditor::drawCamera(Config const& c) {
        auto live = recorder().webcam.latest();
        Image const& img = live ? *live : m->placeholder;
        m->camAspect = (float)img.width / img.height;
        m->overlay.drawWebcam(m->canvas.data(), m->w, m->h, img, c);
    }

    void LayoutEditor::drawHeart(Config const& c) {
        Ticks at = now();
        int bpm = recorder().heart.bpm();
        auto hist = recorder().heart.history(at - secs(31), at);
        if (!bpm) {
            bpm = 142;
            hist.clear();
            for (int i = 30; i >= 0; --i)
                hist.push_back({at - secs(i), 128 + (int)(12 * std::sin(i * .5f)) + (30 - i) / 2});
        }
        m->overlay.drawHeart(m->canvas.data(), m->w, m->h, bpm, hist, at, c);
    }

    static Stats exampleStats(Ticks at) {
        Stats st;
        st.level = "Stereo Madness";
        st.creator = "RobTop";
        st.attempt = 128;
        st.best = 72;
        st.percent = 41;
        st.deaths = 127;
        st.clicks = 940;
        st.fps = 60;
        st.attemptStart = at - secs(23.4);
        st.sessionStart = at - secs(1260);
        return st;
    }

    void LayoutEditor::drawItems(Config const& c) {
        m->boxes.clear();
        Ticks at = now();
        Stats st = recorder().stats();
        if (st.level.empty())
            st = exampleStats(at);
        DrawContext ctx{at, recorder().heart.bpm(), recorder().mic.level(), &st, &recorder().browser};
        int slot = 0;
        auto shown = c.items.begin();
        for (auto& i : config().items) {
            if (shown->on)
                m->boxes.push_back(
                    {&i, m->overlay.drawItem(m->canvas.data(), m->w, m->h, slot, *shown, ctx)}
                );
            ++shown;
            ++slot;
        }
    }

    void LayoutEditor::drawLevelCard(Config const& c) {
        CardInfo info = recorder().stats().card;
        if (info.name.empty())
            info = {"Stereo Madness", "RobTop", "Easy", 128, nullptr};
        m->card = drawCard(m->canvas.data(), m->w, m->h, info, c);
    }

    void LayoutEditor::showCanvas() {
        std::vector<uint8_t> rgba(m->canvas.size());
        for (size_t i = 0; i < rgba.size(); i += 4) {
            rgba[i] = m->canvas[i + 2];
            rgba[i + 1] = m->canvas[i + 1];
            rgba[i + 2] = m->canvas[i];
            rgba[i + 3] = 255;
        }
        auto tex = new CCTexture2D();
        if (tex->initWithData(
                rgba.data(), kCCTexture2DPixelFormat_RGBA8888, m->w, m->h, CCSize(m->w, m->h)
            )) {
            m->sprite->setTexture(tex);
            m->sprite->setTextureRect({CCPointZero, tex->getContentSize()});
            m->sprite->setScaleX(getContentWidth() / tex->getContentSize().width);
            m->sprite->setScaleY(getContentHeight() / tex->getContentSize().height);
        }
        tex->release();
    }

    void LayoutEditor::update(float dt) {
        m->sinceDraw += dt;
        if (m->sinceDraw > .05f)
            redraw();
    }

    void LayoutEditor::onEnter() {
        CCNode::onEnter();
        CCTouchDispatcher::get()->addTargetedDelegate(this, kCCMenuHandlerPriority, true);
    }

    void LayoutEditor::onExit() {
        CCTouchDispatcher::get()->removeDelegate(this);
        CCNode::onExit();
    }

    float* LayoutEditor::spot(float*& y) {
        auto& c = config();
        switch (m->dragging) {
        case Impl::Cam:
            y = m->vertical ? &c.vCamY : &c.camY;
            return m->vertical ? &c.vCamX : &c.camX;
        case Impl::HeartRate:
            y = m->vertical ? &c.vHeartY : &c.heartY;
            return m->vertical ? &c.vHeartX : &c.heartX;
        case Impl::Thing:
            y = m->vertical ? &m->item->vy : &m->item->y;
            return m->vertical ? &m->item->vx : &m->item->x;
        case Impl::Card:
            y = &c.cardY;
            return &c.cardX;
        case Impl::Game:
            y = &c.vGameY;
            return &m->unused;
        default:
            return nullptr;
        }
    }

    Box LayoutEditor::boxNow() {
        Config const c = view();
        if (m->dragging == Impl::Cam)
            return webcamBox(c, m->w, m->h, m->camAspect);
        if (m->dragging == Impl::HeartRate)
            return heartBox(c, m->w, m->h);
        if (m->dragging == Impl::Game)
            return gameBox(c, m->w, m->h);
        if (m->dragging == Impl::Card)
            return place(c.cardX, c.cardY, m->card.w, m->card.h, m->w, m->h);
        auto shown = c.items.begin();
        for (auto& i : config().items) {
            if (&i == m->item)
                for (auto& [item, b] : m->boxes)
                    if (item == &i)
                        return place(shown->x, shown->y, b.w, b.h, m->w, m->h);
            ++shown;
        }
        return {};
    }

    bool LayoutEditor::grab(int what, Box b, float x, float y) {
        bool inside = x >= b.x && y >= b.y && x < b.x + b.w && y < b.y + b.h;
        m->dragging = inside ? (Impl::What)what : Impl::None;
        m->grab = CCPoint(x - b.x - b.w / 2.f, y - b.y - b.h / 2.f);
        return inside;
    }

    bool LayoutEditor::ccTouchBegan(CCTouch* t, CCEvent*) {
        if (!nodeIsVisible(this))
            return false;
        auto p = convertTouchToNodeSpace(t);
        float s = m->w / getContentWidth(), x = p.x * s, y = m->h - p.y * s;
        Config const c = view();
        auto hit = [&](Impl::What what) {
            m->dragging = what;
            return grab(what, boxNow(), x, y);
        };
        if (c.card && !m->vertical && grab(Impl::Card, m->card, x, y)) {
            m->item = nullptr;
            return true;
        }
        for (auto it = m->boxes.rbegin(); it != m->boxes.rend(); ++it) {
            m->item = it->first;
            if (hit(Impl::Thing))
                return true;
        }
        m->item = nullptr;
        return (c.heart != (int)HeartSource::Off && hit(Impl::HeartRate)) || (c.cam && hit(Impl::Cam)) ||
               (m->vertical && hit(Impl::Game));
    }

    void LayoutEditor::ccTouchMoved(CCTouch* t, CCEvent*) {
        float* fy = nullptr;
        float* fx = spot(fy);
        if (!fx)
            return;
        auto p = convertTouchToNodeSpace(t);
        float s = m->w / getContentWidth();
        *fx = std::clamp((p.x * s - m->grab.x) / m->w, 0.f, 1.f);
        *fy = std::clamp((m->h - p.y * s - m->grab.y) / m->h, 0.f, 1.f);
        Box b = boxNow();
        if (b.x < 14)
            *fx = 0;
        else if (b.x + b.w > m->w - 14)
            *fx = 1;
        else if (std::abs(*fx - .5f) < .02f)
            *fx = .5f;
        if (b.y < 14)
            *fy = 0;
        else if (b.y + b.h > m->h - 14)
            *fy = 1;
        else if (std::abs(*fy - .5f) < .03f)
            *fy = .5f;
        redraw();
    }

    void LayoutEditor::ccTouchEnded(CCTouch*, CCEvent*) {
        m->dragging = Impl::None;
        saveConfig();
    }
}
