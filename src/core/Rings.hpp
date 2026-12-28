#pragma once
#include "Common.hpp"
#include <deque>

namespace gdclip {
    class AudioRing {
    public:
        void reset(int rate, int channels, double seconds) {
            std::lock_guard lock(m_mutex);
            m_rate = rate;
            m_channels = channels;
            m_frames = static_cast<int64_t>(rate * seconds);
            m_data.assign(m_frames * channels, 0);
            m_cursor = -1;
        }

        void grow(double seconds) {
            std::lock_guard lock(m_mutex);
            auto frames = static_cast<int64_t>(m_rate * seconds);
            if (!m_frames || frames <= m_frames)
                return;
            std::vector<int16_t> data(frames * m_channels, 0);
            for (int64_t f = std::max(m_first, m_cursor - m_frames); f < m_cursor; ++f)
                for (int c = 0; c < m_channels; ++c)
                    data[(f % frames) * m_channels + c] = m_data[(f % m_frames) * m_channels + c];
            m_data = std::move(data);
            m_frames = frames;
        }

        void write(Ticks start, float const* in, int frames, int inChannels, bool exact = false) {
            std::lock_guard lock(m_mutex);
            if (!m_frames || frames <= 0)
                return;
            int64_t want = toFrame(start);
            if (m_cursor < 0) {
                m_cursor = want;
                m_first = want;
                m_late = 0;
            }
            int64_t off = want - m_cursor;
            if (std::llabs(off) > m_rate / (exact ? 200 : 12))
                jump(want);
            else {
                m_late += (off - m_late) * .02;
                if (std::abs(m_late) > m_rate * .03)
                    jump(m_cursor + std::llround(m_late));
            }
            int count = frames;
            m_steady += frames;
            if (m_steady >= 2000 && std::abs(m_late) > m_rate * .002) {
                m_steady = 0;
                int step = m_late > 0 ? 1 : -1;
                count += step;
                m_late -= step;
            }
            double const stretch = (frames - 1.) / std::max(count - 1, 1);
            for (int i = 0; i < count; ++i, ++m_cursor) {
                int16_t* dst = &m_data[(m_cursor % m_frames) * m_channels];
                double at = count == frames ? i : i * stretch;
                int a = std::min((int)at, frames - 1), b = std::min(a + 1, frames - 1);
                float mix = (float)(at - a);
                for (int c = 0; c < m_channels; ++c) {
                    int from = std::min(c, inChannels - 1);
                    float v =
                        in ? in[a * inChannels + from] * (1 - mix) + in[b * inChannels + from] * mix : 0.f;
                    dst[c] = static_cast<int16_t>(std::clamp(v, -1.f, 1.f) * 32767.f);
                }
            }
        }

        std::vector<float> read(Ticks start, int64_t frames) const {
            std::lock_guard lock(m_mutex);
            std::vector<float> out(std::max<int64_t>(frames, 0) * m_channels, 0.f);
            if (m_cursor < 0)
                return out;
            int64_t at = toFrame(start);
            int64_t lo = std::max({at, m_first, m_cursor - m_frames});
            int64_t hi = std::min(at + frames, m_cursor);
            for (int64_t f = lo; f < hi; ++f) {
                int16_t const* src = &m_data[(f % m_frames) * m_channels];
                for (int c = 0; c < m_channels; ++c)
                    out[(f - at) * m_channels + c] = src[c] / 32767.f;
            }
            return out;
        }

        int rate() const {
            return m_rate;
        }

        int channels() const {
            return m_channels;
        }

    private:
        int64_t toFrame(Ticks t) const {
            return (t / kSecond) * m_rate + (t % kSecond) * m_rate / kSecond;
        }

        void jump(int64_t to) {
            for (int64_t f = std::max(m_cursor, to - m_frames); f < to; ++f)
                for (int c = 0; c < m_channels; ++c)
                    m_data[(f % m_frames) * m_channels + c] = 0;
            m_cursor = to;
            m_late = 0;
        }

        mutable std::mutex m_mutex;
        std::vector<int16_t> m_data;
        int m_rate = 48000;
        int m_channels = 1;
        int64_t m_frames = 0;
        int64_t m_cursor = -1;
        int64_t m_first = 0;
        double m_late = 0;
        int m_steady = 0;
    };

    struct Packet {
        std::vector<uint8_t> data;
        Ticks pts = 0;
        bool key = false;
    };

    using PacketPtr = std::shared_ptr<Packet const>;

    class PacketRing {
    public:
        void push(PacketPtr p) {
            std::lock_guard lock(m_mutex);
            m_bytes += p->data.size();
            m_packets.push_back(std::move(p));
        }

        void trim(Ticks oldest) {
            std::lock_guard lock(m_mutex);
            while (m_packets.size() > 1) {
                size_t next = 1;
                while (next < m_packets.size() && !m_packets[next]->key)
                    ++next;
                if (next >= m_packets.size() || m_packets[next]->pts > oldest)
                    break;
                for (size_t i = 0; i < next; ++i) {
                    m_bytes -= m_packets.front()->data.size();
                    m_packets.pop_front();
                }
            }
        }

        std::vector<PacketPtr> range(Ticks from, Ticks to) const {
            std::lock_guard lock(m_mutex);
            size_t begin = m_packets.size();
            for (size_t i = 0; i < m_packets.size(); ++i) {
                if (!m_packets[i]->key)
                    continue;
                if (begin == m_packets.size() || m_packets[i]->pts <= from)
                    begin = i;
                if (m_packets[i]->pts > from)
                    break;
            }
            std::vector<PacketPtr> out;
            for (size_t i = begin; i < m_packets.size() && m_packets[i]->pts <= to; ++i)
                out.push_back(m_packets[i]);
            return out;
        }

        void clear() {
            std::lock_guard lock(m_mutex);
            m_packets.clear();
            m_bytes = 0;
        }

        size_t bytes() const {
            std::lock_guard lock(m_mutex);
            return m_bytes;
        }

    private:
        mutable std::mutex m_mutex;
        std::deque<PacketPtr> m_packets;
        size_t m_bytes = 0;
    };
}
