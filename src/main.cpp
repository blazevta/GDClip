#include "Capture.hpp"
#include "LevelCard.hpp"
#include "Noclip.hpp"
#include "Settings.hpp"
#include "ui/Menu.hpp"
#include <Geode/Geode.hpp>
#include <Geode/loader/GameEvent.hpp>
#include <Geode/modify/CCEGLView.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/ui/BasedButtonSprite.hpp>
#include <Geode/ui/Notification.hpp>
#include <limits>
#include <map>

using namespace geode::prelude;
using namespace gdclip;

namespace {
    int g_session = 0;

    void requestClip(
        PlayLayer* layer, std::string const& what, LengthMode mode, Ticks attemptStart, float seconds,
        float after, bool win = false
    ) {
        Ticks at = now();
        ClipRequest r;
        r.moment = at;
        r.start = mode == LengthMode::FullAttempt ? attemptStart : std::max(at - secs(seconds), Ticks(0));
        r.end = at + secs(after);
        r.win = win;
        std::string level =
            layer && layer->m_level ? std::string(layer->m_level->m_levelName) : "Geometry Dash";
        r.name = fmt::format("{} - {} - {}", level, what, stamp());
        recorder().clip(std::move(r));
    }
}

class $modify(ClipPlayLayer, PlayLayer) {
    struct Fields {
        Ticks attemptStart = 0;
        int best = 0;
        bool dead = false, won = false;
        bool noclip = false;
        int survived = 0;
        Ticks lastHit = 0;
        int session = 0;
        int from = -1;
        std::map<int, int> runs;

        ~Fields() {
            if (session == g_session)
                recorder().endSession();
        }
    };

    static void onModify(auto& self) {
        if (!self.setHookPriority("PlayLayer::destroyPlayer", std::numeric_limits<int>::min() + 1))
            log::warn("Noclip deaths may not be counted");
    }

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        capture::lastShot().clear();
        if (!PlayLayer::init(level, dontCreateObjects))
            return false;
        int id = level->m_levelID.value();
        std::string name = level->m_levelName;
        enterLevel(id > 0 ? std::to_string(id) : "name:" + name, name);
        m_fields->session = ++g_session;
        m_fields->attemptStart = now();
        m_fields->best = level->m_normalPercent.value();
        capture::hookAudio();
        CardInfo card = cardFor(level);
        recorder().updateStats([&](Stats& s) {
            s = {};
            s.card = card;
            s.level = std::string(level->m_levelName);
            s.creator = std::string(level->m_creatorName);
            s.platformer = level->isPlatformer();
            s.best = m_fields->best;
            s.sessionStart = s.attemptStart = m_fields->attemptStart;
        });
        recorder().beginSession();
        return true;
    }

    void resetLevel() {
        PlayLayer::resetLevel();
        auto f = m_fields.self();
        f->attemptStart = now();
        f->best = m_level->m_normalPercent.value();
        f->dead = f->won = f->noclip = false;
        f->survived = 0;
        f->lastHit = 0;
        f->from = -1;
        recorder().updateStats([&](Stats& s) {
            s.wonAt = 0;
            s.card.attempts = m_level->m_attempts.value();
            s.attemptStart = f->attemptStart;
            s.attempt = m_attempts;
            s.best = f->best;
            s.percent = 0;
        });
    }

    void findStart() {
        auto f = m_fields.self();
        if (f->from < 0 && !f->dead && now() - f->attemptStart > secs(.05))
            f->from = m_isTestMode && !m_isPlatformer ? getCurrentPercentInt() : 0;
    }

    void checkNoclip() {
        if (noclipOn())
            m_fields->noclip = true;
    }

    bool counts() {
        auto const& c = rules();
        if ((m_isPracticeMode && !c.inPractice) || (m_isTestMode && !c.onRun))
            return false;
        checkNoclip();
        auto f = m_fields.self();
        switch ((Noclip)c.noclip) {
        case Noclip::Never:
            return !f->noclip;
        case Noclip::NoDeaths:
            return f->survived == 0;
        case Noclip::Under5:
            return f->survived < 5;
        case Noclip::Under10:
            return f->survived < 10;
        default:
            return true;
        }
    }

    std::string runName(int percent) {
        auto const& c = rules();
        auto f = m_fields.self();
        int from = f->from;
        bool best = from >= 0 && percent - from >= c.runLength && percent > f->runs[from];
        if (!best && !c.onEveryDeath)
            return "";
        if (best)
            f->runs[from] = percent;
        return from < 0 ? fmt::format("{}%", percent) : fmt::format("{}-{}% run", from, percent);
    }

    std::string deathName(int percent) {
        auto const& c = rules();
        if (m_isPlatformer)
            return c.onEveryDeath ? fmt::format("Attempt {}", m_attempts) : "";
        if (m_isTestMode)
            return runName(percent);
        bool best = !m_isPracticeMode && percent > m_fields->best;
        bool past = c.onPercent && percent >= c.percent;
        if (!(c.onBest && best) && !past && !c.onEveryDeath)
            return "";
        return fmt::format("{}%{}", percent, best ? " new best" : "");
    }

    void countNoclipHit() {
        auto f = m_fields.self();
        f->noclip = true;
        Ticks at = now();
        if (at - f->lastHit > secs(.1))
            ++f->survived;
        f->lastHit = at;
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        int percent = m_isPlatformer ? 0 : getCurrentPercentInt();
        PlayLayer::destroyPlayer(player, object);
        auto f = m_fields.self();
        if (object && object == m_anticheatSpike)
            return;
        if (f->dead || f->won || !m_player1)
            return;
        if (!m_player1->m_isDead) {
            if (object && (player == m_player1 || player == m_player2))
                countNoclipHit();
            return;
        }
        f->dead = true;
        recorder().updateStats([](Stats& s) { ++s.deaths; });
        if (!counts())
            return;
        auto what = deathName(percent);
        if (what.empty())
            return;
        auto const& c = rules();
        requestClip(this, what, (LengthMode)c.deathMode, f->attemptStart, c.deathSeconds, c.afterDeath);
    }

    void clipWin() {
        auto const& c = rules();
        auto f = m_fields.self();
        bool run = m_isTestMode && !m_isPlatformer;
        if (!c.onWin || !counts() || (run && (f->from < 0 || 100 - f->from < c.runLength)))
            return;
        std::string what = run ? fmt::format("{}-100% run", f->from) : "Complete";
        if (f->noclip)
            what += " (noclip)";
        requestClip(this, what, (LengthMode)c.winMode, f->attemptStart, c.winSeconds, c.reaction, true);
    }

    void levelComplete() {
        auto f = m_fields.self();
        bool first = !f->won;
        f->won = true;
        if (first) {
            recorder().updateStats([](Stats& s) { s.wonAt = now(); });
            clipWin();
        }
        PlayLayer::levelComplete();
    }

    void onQuit() {
        if (m_fields->session == g_session)
            recorder().endSession();
        PlayLayer::onQuit();
    }
};

class $modify(GJBaseGameLayer) {
    void handleButton(bool down, int button, bool isPlayer1) {
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
        if (!recorder().active() || static_cast<GJBaseGameLayer*>(PlayLayer::get()) != this)
            return;
        Ticks at = now();
        recorder().click(at);
        if (button != static_cast<int>(PlayerButton::Jump))
            return;
        recorder().updateStats([&](Stats& s) {
            s.held[isPlayer1 ? 0 : 1] = down;
            if (!down)
                return;
            ++s.clicks;
            s.presses.push_back(at);
            while (s.presses.front() < at - secs(3))
                s.presses.pop_front();
        });
    }
};

class $modify(ClipView, CCEGLView) {
    static void countFrame(ClipPlayLayer* level) {
        static Ticks since = 0;
        static int frames = 0, fps = 0;
        Ticks at = now();
        level->findStart();
        ++frames;
        if (at - since > secs(.5)) {
            level->checkNoclip();
            fps = (int)std::lround(frames / ((double)(at - since) / kSecond));
            since = at;
            frames = 0;
        }
        recorder().updateStats([&](Stats& s) {
            s.fps = fps;
            s.percent = level->m_isPlatformer ? 0.f : level->getCurrentPercent();
            s.attempt = level->m_attempts;
        });
    }

    void swapBuffers() {
        if (auto* level = PlayLayer::get(); level && recorder().active())
            countFrame(static_cast<ClipPlayLayer*>(level));
        capture::onFrame();
        CCEGLView::swapBuffers();
    }
};

class $modify(ClipPauseLayer, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();
        auto icon = CCSprite::create("pause-icon.png"_spr);
        auto spr = CircleButtonSprite::create(icon, CircleBaseColor::Red, CircleBaseSize::Small);
        auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(ClipPauseLayer::onGDClip));
        btn->setID("gdclip-button"_spr);
        auto menu = CCMenu::createWithItem(btn);
        menu->setID("gdclip-menu"_spr);
        menu->setPosition(CCDirector::get()->getWinSize().width - 28.f, 28.f);
        this->addChild(menu, 10);
        queueInMainThread([self = WeakRef<PauseLayer>(this), menu = WeakRef<CCNode>(menu),
                           btn = WeakRef<CCNode>(btn)] {
            auto layer = self.lock();
            auto m = menu.lock(), b = btn.lock();
            if (!layer || !m || !b)
                return;
            for (int i = 0; i < 6 && touches(layer, b, worldBox(b)); ++i)
                m->setPositionX(m->getPositionX() - 20.f);
        });
    }

    static CCRect worldBox(CCNode* n) {
        auto a = n->convertToWorldSpace({0, 0}), b = n->convertToWorldSpace(CCPoint(n->getContentSize()));
        return {std::min(a.x, b.x), std::min(a.y, b.y), std::abs(b.x - a.x), std::abs(b.y - a.y)};
    }

    static bool touches(CCNode* under, CCNode* mine, CCRect const& at) {
        for (auto child : CCArrayExt<CCNode*>(under->getChildren())) {
            if (child == mine || !child->isVisible())
                continue;
            bool button = typeinfo_cast<CCMenuItem*>(child) || typeinfo_cast<Button*>(child);
            if (button ? worldBox(child).intersectsRect(at) : touches(child, mine, at))
                return true;
        }
        return false;
    }

    void onGDClip(CCObject*) {
        ui::openMenu();
    }
};

$on_game(Exiting) {
    recorder().flush(30);
}

static void clipSaved(ClipResult r) {
    log::info("Clip {}: {} {}", r.ok ? "saved" : "failed", r.path, r.error);
    if (!r.warning.empty())
        log::warn("{}", r.warning);
    queueInMainThread([r] {
        ui::clipsChanged();
        if (!r.ok)
            Notification::create("Clip failed: " + r.error, NotificationIcon::Error, NOTIFICATION_LONG_TIME)
                ->show();
        else if (config().notify)
            Notification::create(
                fmt::format("Clip saved ({:.0f}s)", r.seconds), CCSprite::create("flame.png"_spr)
            )
                ->show();
    });
}

$on_mod(Loaded) {
    loadConfig();
    recorder().onSaved = clipSaved;
    listenForKeybindSettingPresses("clip-now", [](Keybind const&, bool down, bool repeat, double) {
        if (!down || repeat || !recorder().active())
            return;
        requestClip(PlayLayer::get(), "Clip", LengthMode::Seconds, 0, rules().deathSeconds, 0.f);
        Notification::create("Clipped", CCSprite::create("flame.png"_spr), .6f)->show();
    });
}
