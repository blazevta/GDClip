#include "../core/Browser.hpp"
#include "../core/Encoder.hpp"
#include <cstdio>
#include <fstream>
#include <set>
using namespace gdclip;

int main(int, char** a) {
    ComScope com;
    int bad = 0;
    auto check = [&](bool ok, char const* w) {
        if (!ok) {
            printf("  !! %s\n", w);
            ++bad;
        }
    };
    check(
        Browser::cleanUrl(" example.com/x ") == "https://example.com/x" &&
            Browser::cleanUrl("javascript:alert(1)").empty() &&
            Browser::cleanUrl("edge://settings").empty() &&
            Browser::cleanUrl("C:\\a\\b.html") == "file:///C:/a/b.html",
        "url rules"
    );
    std::string dir = a[1];
    std::ofstream(dir + "\\page.html")
        << "<body style='margin:0'><div style='width:100px;height:100px;background:#ff8000'></div>"
           "<div id=m "
           "style='position:absolute;top:150px;width:40px;height:40px;background:rgba(0,0,255,.5)'></div>"
           "<script>let x=0;setInterval(()=>{x=(x+7)%300;m.style.left=x+'px'},30)</script>";
    PageSource p{dir + "\\page.html", 400, 300};
    int index = 0;
    for (auto& exe : Browser::installed()) {
        printf("%s\n", narrow(exe).c_str());
        Browser b;
        b.startWith(index);
        b.profileDir = widen(dir) + L"\\profile" + std::to_wstring(index++);
        Ticks t0 = now();
        b.show({p});
        std::set<Image const*> seen;
        ImagePtr last;
        Ticks first = 0;
        std::vector<ImagePtr> hold;
        while (now() - t0 < secs(12) && !(first && now() - first > secs(3))) {
            if (auto i = b.latest(p)) {
                if (!first)
                    first = now();
                if (seen.insert(i.get()).second)
                    hold.push_back(i);
                last = i;
            }
            Sleep(5);
        }
        printf(
            "status: %s, first frame %.1fs, %zu frames in 3s\n", b.status().c_str(),
            first ? (first - t0) / 1e7 : -1, seen.size()
        );
        check(last != nullptr, "no picture");
        if (last) {
            auto px = [&](int x, int y) {
                return &last->bgra[((size_t)y * last->width + x) * 4];
            };
            printf(
                "%dx%d solid BGRA %d,%d,%d,%d  empty alpha %d\n", last->width, last->height, px(50, 50)[0],
                px(50, 50)[1], px(50, 50)[2], px(50, 50)[3], px(380, 280)[3]
            );
            check(last->width == 400 && last->height == 300, "wrong size");
            check(px(50, 50)[2] > 240 && px(50, 50)[1] > 110 && px(50, 50)[3] == 255, "wrong colour");
            check(px(380, 280)[3] == 0, "background isn't transparent");
            check(seen.size() > 15, "not animating");
        }
    }
    printf(bad ? "FAILED %d\n" : "ALL OK\n", bad);
    return bad;
}
