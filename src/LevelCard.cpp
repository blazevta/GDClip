#include "LevelCard.hpp"
#include <Geode/Geode.hpp>
#include <Geode/binding/GJDifficultySprite.hpp>

using namespace geode::prelude;

namespace gdclip {
    static ImagePtr difficultyFace(int difficulty) {
        auto spr = GJDifficultySprite::create(difficulty, GJDifficultyName::Short);
        if (!spr)
            return nullptr;
        auto size = spr->getScaledContentSize();
        auto target = CCRenderTexture::create((int)std::ceil(size.width), (int)std::ceil(size.height));
        if (!target)
            return nullptr;
        spr->setAnchorPoint({.5f, .5f});
        spr->setPosition(size / 2);
        target->beginWithClear(0, 0, 0, 0);
        spr->visit();
        target->end();
        auto img = target->newCCImage();
        if (!img)
            return nullptr;
        std::shared_ptr<Image> out;
        int w = img->getWidth(), h = img->getHeight();
        if (auto* data = img->getData(); data && w > 0 && h > 0) {
            out = std::make_shared<Image>();
            out->width = w;
            out->height = h;
            out->bgra.assign(data, data + (size_t)w * h * 4);
            for (size_t i = 0; i < out->bgra.size(); i += 4)
                std::swap(out->bgra[i], out->bgra[i + 2]);
        }
        img->release();
        return out;
    }

    CardInfo cardFor(GJGameLevel* level) {
        static constexpr char const* names[] = {
            "",           "Easy",       "Normal",       "Hard",         "Harder",       "Insane",
            "Hard Demon", "Easy Demon", "Medium Demon", "Insane Demon", "Extreme Demon"
        };
        CardInfo c;
        c.name = level->m_levelName;
        c.creator = level->m_creatorName;
        c.attempts = level->m_attempts.value();
        bool main = level->m_levelType == GJLevelType::Main;
        if (main && c.creator.empty())
            c.creator = "RobTop";
        int face = main ? (int)level->m_difficulty : level->getAverageDifficulty();
        if (level->m_autoLevel) {
            c.difficulty = "Auto";
            c.face = difficultyFace(-1);
            return c;
        }
        if (!main && level->m_demon.value() > 0) {
            int kind = level->m_demonDifficulty;
            face = kind >= 3 && kind <= 6 ? kind + 4 : 6;
        }
        if (face < 1 || face > 10)
            return c;
        c.difficulty = main && face == 6 ? "Demon" : names[face];
        c.face = difficultyFace(face);
        return c;
    }
}
