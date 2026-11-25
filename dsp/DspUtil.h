// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV - small DSP helpers shared by the engine. Original code, C++17, header-only, no allocation, no OS headers.
#pragma once

#include <cmath>
#include <cstdint>

#if !defined(TINYV_NO_FTZ) && (defined(__SSE__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 1))
#include <xmmintrin.h>
#define TINYV_HAVE_SSE 1
#endif
#if !defined(TINYV_NO_FTZ) && defined(__aarch64__) && (defined(__GNUC__) || defined(__clang__))
#define TINYV_HAVE_FPCR 1
#endif

namespace tinyv {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

// Control-rate granularity: modulation (LFOs, filter cutoff, pitch) is recomputed every kCtrl samples and the filter
// coefficient is ramped linearly in between. 8 samples = 0.18 ms at 44.1 kHz.
constexpr int kCtrl = 8;

template <typename T> inline T clampv(T v, T lo, T hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }

// Anything this small is noise: zero it before it can decay into the denormal range (feedback paths, filter states).
inline float flushTiny(float x) { return (x > -1e-15f && x < 1e-15f) ? 0.0f : x; }

inline bool isDenormal(float x) { return x != 0.0f && std::fabs(x) < 1.17549435e-38f; }

// tanh approximation (Pade 3/2), exact at 0, monotonic, saturates to +-1 at |x| >= 3.
inline float fastTanh(float x)
{
    if (x > 3.0f) return 1.0f;
    if (x < -3.0f) return -1.0f;
    const float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

// sin(2*pi*p) for any p (turns). Range-reduced Taylor series to the 9th power: |error| < 4e-6.
inline float sinTurns(float p)
{
    float t = p - std::floor(p);          // [0, 1)
    float u = 2.0f * t - 1.0f;            // [-1, 1): sin(2*pi*t) = -sin(pi*u)
    if (u > 0.5f) u = 1.0f - u;
    else if (u < -0.5f) u = -1.0f - u;
    const float x = kPi * u;
    const float x2 = x * x;
    const float s = x * (1.0f - x2 * (1.0f / 6.0f - x2 * (1.0f / 120.0f - x2 * (1.0f / 5040.0f - x2 * (1.0f / 362880.0f)))));
    return -s;
}

inline float noteToHz(float note) { return 440.0f * std::exp2((note - 69.0f) * (1.0f / 12.0f)); }
inline float dbToGain(float db) { return std::pow(10.0f, db * 0.05f); }

// Coefficient of a one-pole smoother y += (x - y) * c with time constant `seconds`.
inline float onePoleCoef(float seconds, float sampleRate)
{
    if (seconds <= 0.0f) return 1.0f;
    return 1.0f - std::exp(-1.0f / (seconds * sampleRate));
}

// One-pole lowpass coefficient from a cutoff frequency.
inline float onePoleLpCoef(float hz, float sampleRate)
{
    const float x = std::exp(-kTwoPi * clampv(hz, 1.0f, 0.49f * sampleRate) / sampleRate);
    return 1.0f - x;
}

// Small fast PRNG (xorshift32). Deterministic per instance so renders are reproducible.
struct Rng {
    uint32_t s = 0x9E3779B9u;
    void seed(uint32_t v) { s = v ? v : 0x9E3779B9u; }
    uint32_t next()
    {
        uint32_t x = s;
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
        s = x;
        return x;
    }
    float bipolar() { return static_cast<float>(static_cast<int32_t>(next())) * (1.0f / 2147483648.0f); }   // [-1, 1)
    float unipolar() { return static_cast<float>(next() >> 8) * (1.0f / 16777216.0f); }                    // [0, 1)
};

// ---- band-limited step / ramp residuals ----------------------------------------------------------------------------
// Two-point polynomial BLEP/BLAMP. A discontinuity that happened `d` samples before the current sample (0 <= d < 1) is
// smoothed by correcting the previous sample (`before`) and the current one (`after`). Oscillators run one sample
// behind so the previous sample can still be corrected.
//   step of height h:          before += h * d^2 / 2           after += -h * (1-d)^2 / 2
//   slope change of m/sample:  before += m * d^3 / 6           after +=  m * (1-d)^3 / 6
inline void blepResidual(float h, float d, float& before, float& after)
{
    const float e = 1.0f - d;
    before += 0.5f * h * d * d;
    after -= 0.5f * h * e * e;
}

inline void blampResidual(float m, float d, float& before, float& after)
{
    const float e = 1.0f - d;
    before += m * d * d * d * (1.0f / 6.0f);
    after += m * e * e * e * (1.0f / 6.0f);
}

// ---- denormal guard -------------------------------------------------------------------------------------------------
// Sets flush-to-zero (and denormals-are-zero on x86) for the scope of one processBlock() and restores the caller's mode.
// Build with -DTINYV_NO_FTZ to disable it: the test suite does, to prove the explicit flushing alone keeps state clean.
class ScopedFlushDenormals {
public:
    ScopedFlushDenormals()
    {
#if defined(TINYV_HAVE_FPCR)
        uint64_t fpcr;
        __asm__ __volatile__("mrs %0, fpcr" : "=r"(fpcr));
        saved_ = fpcr;
        fpcr |= (1ull << 24);   // FZ
        __asm__ __volatile__("msr fpcr, %0" : : "r"(fpcr));
#elif defined(TINYV_HAVE_SSE)
        saved_ = _mm_getcsr();
        _mm_setcsr(static_cast<unsigned>(saved_) | 0x8040u);   // FTZ | DAZ
#endif
    }
    ~ScopedFlushDenormals()
    {
#if defined(TINYV_HAVE_FPCR)
        const uint64_t fpcr = saved_;
        __asm__ __volatile__("msr fpcr, %0" : : "r"(fpcr));
#elif defined(TINYV_HAVE_SSE)
        _mm_setcsr(static_cast<unsigned>(saved_));
#else
        (void)saved_;
#endif
    }
    ScopedFlushDenormals(const ScopedFlushDenormals&) = delete;
    ScopedFlushDenormals& operator=(const ScopedFlushDenormals&) = delete;

private:
    uint64_t saved_ = 0;
};

} // namespace tinyv
