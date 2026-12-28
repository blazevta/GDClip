#include "ClipMenu.hpp"
#include "../core/Montage.hpp"
#include <Geode/ui/Notification.hpp>
#include <fstream>
#include <mfapi.h>
#include <shellapi.h>

using namespace geode::prelude;
namespace fs = std::filesystem;

namespace gdclip::ui {
    namespace {
        CCSprite* pictureFromFile(std::wstring const& path) {
            std::ifstream f(path.c_str(), std::ios::binary);
            std::vector<char> d((std::istreambuf_iterator<char>(f)), {});
            if (d.empty())
                return nullptr;
            auto img = new CCImage();
            CCSprite* out = nullptr;
            if (img->initWithImageData(d.data(), (int)d.size(), CCImage::kFmtPng)) {
                auto tex = new CCTexture2D();
                if (tex->initWithImage(img))
                    out = CCSprite::createWithTexture(tex);
                tex->release();
            }
            img->release();
            return out;
        }

        struct {
            std::atomic<bool> busy{false};
            std::atomic<float> done{0};
        } g_progress;

        void makeProgress(std::string level, std::vector<MontageClip> clips, std::wstring folder) {
            if (g_progress.busy.exchange(true))
                return;
            g_progress.done = 0;
            std::thread([=, mbps = config().mbps, thumbs = thumbFolder(), when = stamp()] {
                SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                ComScope com;
                MFStartup(MF_VERSION);
                std::error_code ec;
                fs::create_directories(thumbs, ec);
                std::wstring part = thumbs + L"\\progress.mp4";
                std::wstring name = widen(fmt::format("{} - Progress - {}", level, when));
                std::string error;
                bool ok = makeMontage(clips, part, mbps, g_progress.done, error);
                if (ok && !MoveFileExW(
                              part.c_str(), (folder + L"\\" + name + L".mp4").c_str(), MOVEFILE_COPY_ALLOWED
                          )) {
                    ok = false;
                    error = "couldn't save it in your clips folder";
                }
                auto last = fs::path(clips.back().path).stem().wstring();
                CopyFileW(
                    (thumbs + L"\\" + last + L".png").c_str(), (thumbs + L"\\" + name + L".png").c_str(), TRUE
                );
                MFShutdown();
                g_progress.busy = false;
                queueInMainThread([ok, error] {
                    if (ok)
                        Notification::create("Progress video saved", CCSprite::create("flame.png"_spr))
                            ->show();
                    else
                        Notification::create("Progress video failed: " + error, NotificationIcon::Error)
                            ->show();
                    clipsChanged();
                });
            }).detach();
        }
    }

    static std::pair<std::string, ccColor3B> clipStatus() {
        auto& r = recorder();
        if (!config().enabled)
            return {"GDClip is off", col::Bad};
        if (int n = r.pendingClips())
            return {n == 1 ? "Saving a clip..." : fmt::format("Saving {} clips...", n), col::Ember};
        if (g_progress.busy)
            return {fmt::format("Making a progress video... {:.0f}%", g_progress.done * 100), col::Ember};
        if (!r.active())
            return {"Not in a level", col::Muted};
        auto s = r.videoStatus();
        if (s.starts_with("Can't"))
            return {s, col::Bad};
        return {"Recording", col::Good};
    }

    static std::vector<fs::path> newestClips() {
        std::vector<std::pair<fs::file_time_type, fs::path>> found;
        std::error_code ec;
        for (auto it = fs::directory_iterator(clipFolder(), ec); !ec && it != fs::directory_iterator();
             it.increment(ec))
            if (it->path().extension() == L".mp4")
                found.push_back({it->last_write_time(ec), it->path()});
        std::sort(found.rbegin(), found.rend());
        std::vector<fs::path> files;
        for (auto& [time, path] : found)
            files.push_back(std::move(path));
        return files;
    }

    static void openFile(fs::path const& path) {
        ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

    static void showInFolder(fs::path const& path) {
        std::wstring args = L"/select,\"" + path.wstring() + L"\"";
        ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
    }

    struct ClipFiles {
        fs::path main, tall, raw, thumb;
        bool hasTall, hasRaw;

        explicit ClipFiles(fs::path const& path)
            : main(path), tall(path.parent_path() / L"Vertical" / path.filename()),
              raw(path.parent_path() / L"Raw" / path.filename()),
              thumb(thumbFolder() + L"\\" + path.stem().wstring() + L".png") {
            std::error_code ec;
            hasTall = fs::exists(tall, ec);
            hasRaw = fs::exists(raw, ec);
        }

        void recycle() const {
            std::wstring from = main.wstring() + L'\0';
            if (hasTall)
                from += tall.wstring() + L'\0';
            if (hasRaw)
                from += raw.wstring() + L'\0';
            SHFILEOPSTRUCTW op{};
            op.wFunc = FO_DELETE;
            op.pFrom = from.c_str();
            op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
            if (SHFileOperationW(&op) == 0)
                DeleteFileW(thumb.c_str());
        }
    };

    static void askDelete(ClipFiles const& clip, std::string const& level) {
        createQuickPopup(
            "Delete clip",
            fmt::format(
                "Delete this <cy>{}</c> clip{}? It goes to the recycle bin.", level,
                clip.hasRaw ? " and its raw footage" : ""
            ),
            "Cancel", "Delete", [clip](auto, bool yes) {
                if (!yes)
                    return;
                clip.recycle();
                clipsChanged();
            }
        );
    }

    void ClipMenu::clipsPage() {
        status(clipStatus);
        auto files = newestClips();
        auto bar = CCNode::create();
        bar->setContentSize({Page, 22});
        auto count = text(
            files.empty() ? "No clips yet"
                          : fmt::format("{} clip{}", files.size(), files.size() == 1 ? "" : "s"),
            .55f, col::Muted
        );
        count->setPosition({4, 11});
        bar->addChild(count);
        auto open = button("Open folder", "folder", Look::Quiet, [] {
            std::error_code e;
            fs::create_directories(clipFolder(), e);
            openFile(clipFolder());
        });
        open->setPosition({Page - open->getScaledContentWidth() / 2, 11});
        bar->addChild(open);
        auto progress = button("Progress video", "progress", Look::Quiet, [this] { showProgress(true); });
        progress->setPosition(
            {Page - open->getScaledContentWidth() - 6 - progress->getScaledContentWidth() / 2, 11}
        );
        bar->addChild(progress);
        add(bar);

        if (files.empty()) {
            row("Nothing here", "F8 clips the last few seconds", 10);
            return;
        }
        for (size_t i = 0; i < std::min<size_t>(files.size(), 40); ++i)
            clipCard(files[i]);
        if (files.size() > 40)
            status([] { return std::pair{std::string("Showing the newest 40"), col::Muted}; });
    }

    void ClipMenu::clipCard(fs::path const& path) {
        ClipFiles const clip(path);
        auto [level, what, when, percent] = parseClipName(narrow(path.stem().wstring()));
        float const h = 46;
        auto n = CCNode::create();
        n->setContentSize({Page, h});
        auto bg = box({Page, h}, col::Row);
        bg->setPosition({Page / 2, h / 2});
        n->addChild(bg);
        auto slot = box({68, 38}, col::Well);
        slot->setPosition({38, h / 2});
        n->addChild(slot);
        if (auto pic = pictureFromFile(clip.thumb.wstring())) {
            pic->setScale(std::min(66 / pic->getContentWidth(), 36.5f / pic->getContentHeight()));
            pic->setPosition({38, h / 2});
            n->addChild(pic);
        }
        float room = clip.hasTall || clip.hasRaw ? 104 : 130;
        auto name = text(level, .65f, col::Cream);
        if (name->getScaledContentWidth() > room)
            name->setScale(.65f * room / name->getScaledContentWidth());
        name->setPosition({80, h / 2 + 8});
        n->addChild(name);
        bool won =
            what.starts_with("Complete") || what.find("-100%") != std::string::npos || what == "Progress";
        auto result = text(what, .55f, won ? col::Good : col::Ember);
        result->setPosition({80, h / 2 - 5});
        n->addChild(result);
        std::error_code ec;
        double mb = fs::file_size(path, ec) / 1e6;
        auto info = text(fmt::format("{}   {:.1f} MB", when.substr(0, 16), mb), .45f, col::Muted);
        info->setPosition({80, h / 2 - 15});
        n->addChild(info);
        clipButtons(n, clip, level);
        add(n);
    }

    void ClipMenu::clipButtons(CCNode* card, ClipFiles const& clip, std::string const& level) {
        float x = Page - 16;
        auto side = [&](char const* iconName, ccColor3B color, std::function<void()> fn) {
            auto b = iconButton(iconName, 11, color, std::move(fn));
            b->setPosition({x, card->getContentHeight() / 2});
            card->addChild(b);
            x -= 25;
        };
        side("trash", col::Muted, [clip, level] { askDelete(clip, level); });
        if (!clip.hasTall || !clip.hasRaw)
            side("folder", col::Muted, [path = clip.main] { showInFolder(path); });
        side("play", col::Ember, [path = clip.main] { openFile(path); });
        if (clip.hasTall)
            side("vertical", col::Ember, [path = clip.tall] { openFile(path); });
        if (clip.hasRaw)
            side("raw", col::Ember, [path = clip.raw] { openFile(path); });
    }

    void ClipMenu::showProgress(bool on) {
        later([on](ClipMenu& menu) {
            menu.m_progress = on;
            menu.showTab(Clips);
        });
    }

    void ClipMenu::progressPage() {
        auto bar = CCNode::create();
        bar->setContentSize({Page, 20});
        auto back = button("Back", nullptr, Look::Quiet, [this] { showProgress(false); });
        back->setPosition({back->getScaledContentWidth() / 2, 10});
        bar->addChild(back);
        add(bar);
        status([]() -> Status {
            if (g_progress.busy)
                return {fmt::format("Making it... {:.0f}%", g_progress.done * 100), col::Ember};
            return {"Joins your new bests on a level into one video", col::Muted};
        });
        auto wide = progressClips(clipFolder()), tall = progressClips(clipFolder() + L"\\Vertical");
        if (wide.empty()) {
            row("Nothing yet", "You need at least 2 new best clips on the same level", 10);
            return;
        }
        std::vector<std::string> order;
        for (auto const& [level, clips] : wide)
            order.push_back(level);
        auto newest = [&](std::string const& level) {
            std::string when;
            for (auto const& c : wide[level])
                when = std::max(when, c.when);
            return when;
        };
        std::sort(order.begin(), order.end(), [&](auto& a, auto& b) { return newest(a) > newest(b); });
        for (auto const& level : order) {
            auto const& clips = wide[level];
            std::string note =
                fmt::format("{} clips, {} to {}", clips.size(), clips.front().label, clips.back().label);
            bool both = tall.contains(level);
            auto r = row(level.c_str(), note.c_str(), both ? 130 : 70);
            auto make = button("Make", "play", Look::Solid, [level, clips] {
                makeProgress(level, clips, clipFolder());
            });
            put(r, make);
            if (both)
                put(r,
                    button(
                        "Vertical", nullptr, Look::Quiet,
                        [level, clips = tall[level]] {
                            makeProgress(level, clips, clipFolder() + L"\\Vertical");
                        }
                    ),
                    16 + make->getScaledContentWidth());
        }
    }
}
