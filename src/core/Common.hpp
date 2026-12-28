#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace gdclip {
    using Ticks = int64_t;
    constexpr Ticks kSecond = 10'000'000;

    inline Ticks now() {
        static LARGE_INTEGER freq = [] {
            LARGE_INTEGER f;
            QueryPerformanceFrequency(&f);
            return f;
        }();
        LARGE_INTEGER c;
        QueryPerformanceCounter(&c);
        return (c.QuadPart / freq.QuadPart) * kSecond +
               (c.QuadPart % freq.QuadPart) * kSecond / freq.QuadPart;
    }

    inline Ticks secs(double s) {
        return static_cast<Ticks>(s * kSecond);
    }

    inline std::wstring widen(std::string const& s) {
        if (s.empty())
            return {};
        int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
        std::wstring w(n, 0);
        MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
        return w;
    }

    inline std::string narrow(std::wstring const& w) {
        if (w.empty())
            return {};
        int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
        std::string s(n, 0);
        WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
        return s;
    }

    template <class F>
    void splitRows(int rows, F const& fn) {
        constexpr int kParts = 3;

        struct Shared {
            F const& fn;
            int rows;
            std::atomic<int> next{0};

            void work() {
                int i = next++;
                if (i < kParts)
                    fn(rows * i / kParts, rows * (i + 1) / kParts);
            }
        } shared{fn, rows};

        auto* work = CreateThreadpoolWork(
            [](PTP_CALLBACK_INSTANCE, void* p, PTP_WORK) { static_cast<Shared*>(p)->work(); }, &shared,
            nullptr
        );
        if (!work)
            return fn(0, rows);
        for (int i = 1; i < kParts; ++i)
            SubmitThreadpoolWork(work);
        shared.work();
        WaitForThreadpoolWorkCallbacks(work, FALSE);
        CloseThreadpoolWork(work);
    }

    struct Device {
        std::string id;
        std::string name;
    };

    struct ComScope {
        HRESULT hr;

        ComScope() : hr(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}

        ~ComScope() {
            if (SUCCEEDED(hr))
                CoUninitialize();
        }
    };
}
