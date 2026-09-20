#pragma once
#ifdef _WIN32
#include <SDL3/SDL.h>
#include <cstdlib>
#if defined(__i386__) || defined(__x86_64__) || defined(_M_IX86) || defined(_M_X64)
#include <emmintrin.h>
#define TTPLAYER_X86_PREMULTIPLY 1
#endif

namespace tts {
#ifdef TTPLAYER_X86_PREMULTIPLY
#if defined(__GNUC__)
__attribute__((target("sse2")))
#endif
inline void premultiplyWindowsSSE2(int width, int height, const void* source, int sourcePitch,
                                   void* destination, int destinationPitch) {
    const auto* src = static_cast<const Uint8*>(source);
    auto* dst = static_cast<Uint8*>(destination);
    const __m128i zero = _mm_setzero_si128();
    const __m128i one = _mm_set1_epi16(1);
    const __m128i alphaMask = _mm_set1_epi32(static_cast<int>(0xff000000u));
    for (int y = 0; y < height; ++y) {
        int x = 0;
        for (; x + 4 <= width; x += 4) {
            const __m128i pixels = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + x * 4));
            __m128i lo = _mm_unpacklo_epi8(pixels, zero);
            __m128i hi = _mm_unpackhi_epi8(pixels, zero);
            __m128i aLo = _mm_shufflehi_epi16(_mm_shufflelo_epi16(lo, _MM_SHUFFLE(3,3,3,3)), _MM_SHUFFLE(3,3,3,3));
            __m128i aHi = _mm_shufflehi_epi16(_mm_shufflelo_epi16(hi, _MM_SHUFFLE(3,3,3,3)), _MM_SHUFFLE(3,3,3,3));
            lo = _mm_mullo_epi16(lo, aLo);
            hi = _mm_mullo_epi16(hi, aHi);
            // Exact floor(product / 255), matching SDL 3.2.10 for all byte pairs.
            lo = _mm_srli_epi16(_mm_add_epi16(_mm_add_epi16(lo, one), _mm_srli_epi16(lo, 8)), 8);
            hi = _mm_srli_epi16(_mm_add_epi16(_mm_add_epi16(hi, one), _mm_srli_epi16(hi, 8)), 8);
            const __m128i rgb = _mm_andnot_si128(alphaMask, _mm_packus_epi16(lo, hi));
            _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + x * 4),
                _mm_or_si128(rgb, _mm_and_si128(pixels, alphaMask)));
        }
        for (; x < width; ++x) {
            const unsigned a = src[x * 4 + 3];
            for (int c = 0; c < 3; ++c) dst[x * 4 + c] = Uint8(unsigned(src[x * 4 + c]) * a / 255);
            dst[x * 4 + 3] = Uint8(a);
        }
        src += sourcePitch;
        dst += destinationPitch;
    }
}
#endif

inline bool premultiplyWindowsPixels(int width, int height, const void* source, int sourcePitch,
                                     void* destination, int destinationPitch) {
#ifdef TTPLAYER_X86_PREMULTIPLY
    static const bool vectorized = SDL_HasSSE2() && std::getenv("TTPLAYER_LEGACY_PREMULTIPLY") == nullptr;
    if (vectorized) {
        premultiplyWindowsSSE2(width, height, source, sourcePitch, destination, destinationPitch);
        return true;
    }
#endif
    return SDL_PremultiplyAlpha(width, height, SDL_PIXELFORMAT_ARGB8888, source, sourcePitch,
        SDL_PIXELFORMAT_ARGB8888, destination, destinationPitch, false);
}
} // namespace tts
#undef TTPLAYER_X86_PREMULTIPLY
#endif
