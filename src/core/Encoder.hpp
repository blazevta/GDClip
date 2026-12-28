#pragma once
#include "Common.hpp"
#include "Rings.hpp"

namespace gdclip {
    struct VideoFormat {
        int width = 0, height = 0, fps = 60, mbps = 14;
        bool operator==(VideoFormat const&) const = default;
    };

    class H264Encoder {
    public:
        H264Encoder();
        ~H264Encoder();
        bool open(VideoFormat const& fmt, std::string& error, bool allowHardware = true);
        void close();
        bool encode(uint8_t const* nv12, Ticks pts, std::vector<PacketPtr>& out);
        void drain(std::vector<PacketPtr>& out);
        std::vector<uint8_t> const& header() const;
        std::string const& name() const;
        bool hardware() const;

    private:
        struct Impl;
        std::unique_ptr<Impl> m;
    };

    struct AudioTrack {
        std::string name;
        std::vector<float> stereo;
    };

    class Mp4Writer {
    public:
        Mp4Writer();
        ~Mp4Writer();
        bool open(
            std::wstring const& path, VideoFormat const& fmt, std::vector<uint8_t> const& header,
            std::vector<std::string> const& tracks, std::string& error
        );
        bool video(Packet const& p, Ticks at, Ticks duration);
        bool audio(int track, float const* stereo, size_t frames, Ticks at);
        bool finish(std::string& error);

    private:
        struct Impl;
        std::unique_ptr<Impl> m;
    };

    bool writeMp4(
        std::wstring const& path, VideoFormat const& fmt, std::vector<uint8_t> const& header,
        std::vector<PacketPtr> const& video, std::vector<AudioTrack> const& audio, std::string& error
    );

    void bgraToNv12(uint8_t const* bgra, int width, int height, uint8_t* nv12);
    bool savePng(std::wstring const& path, uint8_t const* bgra, int width, int height);
}
