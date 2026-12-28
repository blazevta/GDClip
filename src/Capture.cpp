#include "Capture.hpp"
#include "Settings.hpp"
#include <Geode/Geode.hpp>
#include <Geode/binding/FMODAudioEngine.hpp>
#include <Geode/fmod/fmod.hpp>

using namespace geode::prelude;

namespace gdclip::capture {
    namespace {
        struct Slot {
            GLuint pbo = 0;
            Ticks at = 0;
            int w = 0, h = 0;
            bool busy = false;
            int age = 0;
            bool playing = false;
        };

        Slot g_slots[4];
        std::vector<uint8_t> g_shot;
        Ticks g_shotAt = 0;
        GLuint g_fbo = 0, g_color = 0, g_resolveFbo = 0, g_resolveColor = 0;
        int g_w = 0, g_h = 0, g_srcW = 0, g_srcH = 0;
        HGLRC g_context = nullptr;

        void makeTarget(GLuint& fbo, GLuint& rb, int w, int h) {
            if (!fbo) {
                glGenFramebuffers(1, &fbo);
                glGenRenderbuffers(1, &rb);
            }
            glBindRenderbuffer(GL_RENDERBUFFER, rb);
            glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, w, h);
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
        }

        void keepShot(Frame const& f) {
            g_shot.resize(ShotW * ShotH * 4);
            for (int y = 0; y < ShotH; ++y) {
                uint8_t const* a = &f.bgra[(size_t)(y * f.height / ShotH) * f.width * 4];
                uint8_t const* b = &f.bgra[(size_t)((2 * y + 1) * f.height / (2 * ShotH)) * f.width * 4];
                uint8_t* out = &g_shot[y * ShotW * 4];
                for (int x = 0; x < ShotW; ++x, out += 4) {
                    int l = x * f.width / ShotW * 4, r = (2 * x + 1) * f.width / (2 * ShotW) * 4;
                    for (int k = 0; k < 3; ++k)
                        out[k] = (uint8_t)((a[l + k] + a[r + k] + b[l + k] + b[r + k]) / 4);
                    out[3] = 255;
                }
            }
        }

        void collect(Slot& s) {
            glBindBuffer(GL_PIXEL_PACK_BUFFER, s.pbo);
            if (auto f = recorder().takeFrame(s.w, s.h)) {
                if (void* p = glMapBuffer(GL_PIXEL_PACK_BUFFER, GL_READ_ONLY)) {
                    memcpy(f->bgra.data(), p, f->bgra.size());
                    glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
                    f->at = s.at;
                    if (s.playing && s.at - g_shotAt > secs(.4)) {
                        keepShot(*f);
                        g_shotAt = s.at;
                    }
                    recorder().submit(std::move(f));
                }
            }
            s.busy = false;
        }
    }

    namespace {
        class SavedState {
        public:
            SavedState() {
                glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &m_read);
                glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &m_draw);
                glGetIntegerv(GL_RENDERBUFFER_BINDING, &m_renderbuffer);
                glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &m_pack);
                glGetIntegerv(GL_PACK_ALIGNMENT, &m_align);
                m_scissor = glIsEnabled(GL_SCISSOR_TEST);
                glDisable(GL_SCISSOR_TEST);
                glPixelStorei(GL_PACK_ALIGNMENT, 4);
            }

            ~SavedState() {
                glBindFramebuffer(GL_READ_FRAMEBUFFER, m_read);
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_draw);
                glBindRenderbuffer(GL_RENDERBUFFER, m_renderbuffer);
                glBindBuffer(GL_PIXEL_PACK_BUFFER, m_pack);
                glPixelStorei(GL_PACK_ALIGNMENT, m_align);
                if (m_scissor)
                    glEnable(GL_SCISSOR_TEST);
            }

        private:
            GLint m_read, m_draw, m_renderbuffer, m_pack, m_align;
            GLboolean m_scissor;
        };

        bool contextChanged() {
            if (g_context == wglGetCurrentContext())
                return false;
            g_context = wglGetCurrentContext();
            for (auto& s : g_slots)
                s = {};
            g_fbo = g_color = g_resolveFbo = g_resolveColor = 0;
            g_w = g_h = g_srcW = g_srcH = 0;
            return true;
        }

        void collectReady() {
            for (;;) {
                Slot* oldest = nullptr;
                for (auto& s : g_slots)
                    if (s.busy && s.age >= 2 && (!oldest || s.at < oldest->at))
                        oldest = &s;
                if (!oldest)
                    return;
                collect(*oldest);
            }
        }

        void bindScreen(int w, int h) {
            glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
            GLint samples = 0;
            glGetIntegerv(GL_SAMPLES, &samples);
            if (samples <= 0)
                return;
            if (w != g_srcW || h != g_srcH) {
                makeTarget(g_resolveFbo, g_resolveColor, w, h);
                g_srcW = w;
                g_srcH = h;
            }
            glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_resolveFbo);
            glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, g_resolveFbo);
        }

        void grabInto(Slot& slot, int sw, int sh, Ticks at) {
            int want = recorder().targetHeight();
            int h = std::clamp(want ? want : sh, 144, 2160) & ~1;
            int w = std::min((int)std::lround((double)h * sw / sh), 4096) & ~1;
            if (w != g_w || h != g_h) {
                makeTarget(g_fbo, g_color, w, h);
                g_w = w;
                g_h = h;
            }
            bindScreen(sw, sh);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_fbo);
            glBlitFramebuffer(0, 0, sw, sh, 0, h, w, 0, GL_COLOR_BUFFER_BIT, GL_LINEAR);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, g_fbo);
            if (!slot.pbo)
                glGenBuffers(1, &slot.pbo);
            glBindBuffer(GL_PIXEL_PACK_BUFFER, slot.pbo);
            if (slot.w != w || slot.h != h) {
                glBufferData(GL_PIXEL_PACK_BUFFER, (GLsizeiptr)w * h * 4, nullptr, GL_STREAM_READ);
                slot.w = w;
                slot.h = h;
            }
            glReadPixels(0, 0, w, h, GL_BGRA, GL_UNSIGNED_BYTE, nullptr);
            auto* level = PlayLayer::get();
            slot.playing = level && !level->m_isPaused;
            slot.at = at;
            slot.busy = true;
            slot.age = 0;
        }
    }

    std::vector<uint8_t>& lastShot() {
        return g_shot;
    }

    void onFrame() {
        auto& rec = recorder();
        if (!rec.active()) {
            for (auto& s : g_slots)
                s.busy = false;
            return;
        }
        Ticks at = now();
        bool grab = rec.wantsFrame(at), waiting = false;
        for (auto& s : g_slots)
            if (s.busy && ++s.age >= 2)
                waiting = true;
        if (!grab && !waiting)
            return;
        if (contextChanged())
            waiting = false;

        SavedState state;
        if (waiting)
            collectReady();
        if (!grab)
            return;
        RECT rc{};
        GetClientRect(WindowFromDC(wglGetCurrentDC()), &rc);
        auto slot = std::find_if(std::begin(g_slots), std::end(g_slots), [](Slot& s) { return !s.busy; });
        if (slot != std::end(g_slots) && rc.right > 15 && rc.bottom > 15)
            grabInto(*slot, rc.right, rc.bottom, at);
    }

    namespace {
        FMOD::System* g_system = nullptr;
        std::atomic<int> g_rate{44100};

        FMOD_RESULT F_CALLBACK
        tap(FMOD_DSP_STATE*, float* in, float* out, unsigned int length, int inCh, int* outCh) {
            memcpy(out, in, sizeof(float) * length * inCh);
            *outCh = inCh;
            recorder().gameAudio(now(), in, (int)length, inCh, g_rate);
            return FMOD_OK;
        }
    }

    void hookAudio() {
        auto* engine = FMODAudioEngine::get();
        if (!engine || !engine->m_system || engine->m_system == g_system)
            return;
        auto* system = engine->m_system;
        int rate = 44100;
        system->getSoftwareFormat(&rate, nullptr, nullptr);
        g_rate = rate;
        FMOD_DSP_DESCRIPTION desc{};
        desc.pluginsdkversion = FMOD_PLUGIN_SDK_VERSION;
        strcpy_s(desc.name, "GDClip");
        desc.version = 0x00010000;
        desc.numinputbuffers = 1;
        desc.numoutputbuffers = 1;
        desc.read = &tap;
        FMOD::DSP* dsp = nullptr;
        FMOD::ChannelGroup* master = nullptr;
        if (system->createDSP(&desc, &dsp) != FMOD_OK || system->getMasterChannelGroup(&master) != FMOD_OK ||
            master->addDSP(FMOD_CHANNELCONTROL_DSP_HEAD, dsp) != FMOD_OK) {
            log::warn("Couldn't tap the game audio, clips will have no game sound");
            return;
        }
        g_system = system;
    }
}
