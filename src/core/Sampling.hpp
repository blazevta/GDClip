#pragma once
#include <cstdint>
#include <cstring>
#include <emmintrin.h>
#include <vector>

namespace gdclip {
    struct Columns {
        std::vector<int> at;
        std::vector<int16_t> weights;

        explicit Columns(int count) : at(count), weights((size_t)count * 8) {}

        void set(int x, float p) {
            at[x] = (int)p;
            int f = (int)((p - at[x]) * 256);
            for (int k = 0; k < 4; ++k) {
                weights[x * 8 + k] = (int16_t)(256 - f);
                weights[x * 8 + 4 + k] = (int16_t)f;
            }
        }

        int fraction(int x) const {
            return weights[x * 8 + 4];
        }
    };

    struct Rows {
        uint8_t const *upper, *lower;
        int fraction;

        Rows(uint8_t const* bgra, int width, float p) {
            int y = (int)p;
            fraction = (int)((p - y) * 256);
            upper = bgra + (size_t)y * width * 4;
            lower = upper + (size_t)width * 4;
        }

        void sample(Columns const& cols, int x, uint8_t* out) const {
            __m128i const zero = _mm_setzero_si128();
            __m128i a = _mm_unpacklo_epi8(_mm_loadl_epi64((__m128i const*)(upper + cols.at[x] * 4)), zero);
            __m128i b = _mm_unpacklo_epi8(_mm_loadl_epi64((__m128i const*)(lower + cols.at[x] * 4)), zero);
            a = _mm_mullo_epi16(a, _mm_set1_epi16((int16_t)(256 - fraction)));
            b = _mm_mullo_epi16(b, _mm_set1_epi16((int16_t)fraction));
            __m128i v = _mm_srli_epi16(_mm_add_epi16(a, b), 8);
            v = _mm_mullo_epi16(v, _mm_loadu_si128((__m128i const*)&cols.weights[x * 8]));
            v = _mm_srli_epi16(_mm_add_epi16(v, _mm_srli_si128(v, 8)), 8);
            int px = _mm_cvtsi128_si32(_mm_packus_epi16(v, v)) | (int)0xff000000;
            memcpy(out, &px, 4);
        }

        int channel(Columns const& cols, int x, int k) const {
            int i = cols.at[x] * 4 + k, f = cols.fraction(x);
            int above = upper[i] * (256 - f) + upper[i + 4] * f;
            int below = lower[i] * (256 - f) + lower[i + 4] * f;
            return (above * (256 - fraction) + below * fraction) >> 16;
        }
    };
}
