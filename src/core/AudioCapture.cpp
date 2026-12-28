#include "AudioCapture.hpp"

namespace gdclip {
    WAVEFORMATEX floatFormat(int channels) {
        WAVEFORMATEX fmt{};
        fmt.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
        fmt.nChannels = (WORD)channels;
        fmt.nSamplesPerSec = 48000;
        fmt.wBitsPerSample = 32;
        fmt.nBlockAlign = (WORD)(channels * 4);
        fmt.nAvgBytesPerSec = 48000 * fmt.nBlockAlign;
        return fmt;
    }

    HRESULT readPackets(IAudioCaptureClient* cap, AudioRing& ring, int channels, std::atomic<float>& level) {
        HRESULT hr;
        UINT32 next = 0;
        while (SUCCEEDED(hr = cap->GetNextPacketSize(&next)) && next) {
            BYTE* data;
            UINT32 frames;
            DWORD flags;
            UINT64 qpc = 0;
            if (FAILED(hr = cap->GetBuffer(&data, &frames, &flags, nullptr, &qpc)))
                break;
            bool timed = qpc && !(flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR);
            Ticks at = timed ? (Ticks)qpc : now() - frames * kSecond / 48000;
            auto* pcm = (flags & AUDCLNT_BUFFERFLAGS_SILENT) ? nullptr : (float const*)data;
            ring.write(at, pcm, frames, channels, true);
            float peak = level * .9f;
            if (pcm)
                for (UINT32 i = 0; i < frames * channels; ++i)
                    peak = std::max(peak, std::abs(pcm[i]));
            level = peak;
            cap->ReleaseBuffer(frames);
        }
        return hr;
    }
}
