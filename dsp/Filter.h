// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV - zero-delay-feedback (topology-preserving transform) state-variable filter.
//
//   12 dB/oct: one 2-pole SVF stage, resonant.
//   24 dB/oct: two SVF stages in series (LP->LP, BP->BP, HP->HP) sharing one damping value. At zero resonance each is a
//   Butterworth 2-pole, which gives a soft knee: about -8.5 dB at 1.4x and -18 dB at 2x the cutoff, 24 dB/oct further
//   out. Resonance lowers the damping of both stages, so the peak is broad and the passband drops (up to -4.3 dB in LP);
//   the first stage stops at kStageAMinDamp, so only the second one self-oscillates. The stages are tuned so the cutoff
//   is the -3 dB point at zero resonance; the resonant peak therefore appears above it, near the stage frequency, which
//   drifts down 5 % at full resonance. (Shape, peak position and passband loss black-box measured on a K-Station.)
// Resonance pushes the damping slightly negative at the top of the range so the filter self-oscillates; the band-pass
// integrator state is soft-saturated, which bounds the oscillation amplitude and adds gentle analog-style compression.
// The saturation headroom (kSvfHeadroom) sets how high the resonant peak can rise before it compresses: 16 lets full
// resonance reach about +33 dB on full-level noise (black-box measured on a K-Station: +33 dB at resonance 127).
// The cutoff coefficient g is ramped linearly between control-rate updates.
#pragma once

#include "DspUtil.h"
#include "TinyVParams.h"

namespace tinyv {

constexpr float kSvfHeadroom = 16.0f;
constexpr float kRes24Base = 1.4142f;    // 24 dB: damping of both stages at zero resonance (two Butterworth 2-poles)
constexpr float kStageAMinDamp = 0.1f;   // 24 dB: lowest damping of the first stage (it never self-oscillates)
constexpr float kTune24 = 1.2465f;       // 24 dB LP: stage frequency / -3 dB point at zero resonance (HP: inverse)
constexpr float kTune24Reso = 0.05f;     // 24 dB LP: fraction the stage frequency falls by at full resonance
constexpr float kPassLoss24 = 0.39f;     // 24 dB LP: passband gain loss at high resonance (0.61 = -4.3 dB)

struct SvfStage {
    float ic1 = 0.0f, ic2 = 0.0f;

    inline void tick(float v0, float g, float k, bool saturate, float& lp, float& bp, float& hp)
    {
        const float a1 = 1.0f / (1.0f + g * (g + k));
        const float a2 = g * a1;
        const float a3 = g * a2;
        const float v3 = v0 - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        if (saturate) ic1 = kSvfHeadroom * fastTanh(ic1 * (1.0f / kSvfHeadroom));
        lp = v2;
        bp = v1;
        hp = v0 - k * v1 - v2;
    }

    void flush() { ic1 = flushTiny(ic1); ic2 = flushTiny(ic2); }
    void reset() { ic1 = ic2 = 0.0f; }
};

class MultimodeFilter {
public:
    void setMode(int type, int slope24) { type_ = type; slope24_ = slope24 != 0; }

    // Control-rate update: cutoff in Hz and resonance 0..1. The coefficient glides to the new value over kCtrl samples.
    void setTarget(float cutoffHz, float resonance, float sampleRate)
    {
        const float r = clampv(resonance, 0.0f, 1.0f);
        float tune = 1.0f;
        if (slope24_) tune = type_ == FT_LP ? kTune24 * (1.0f - kTune24Reso * r) : (type_ == FT_HP ? 1.0f / kTune24 : 1.0f);
        const float fc = clampv(cutoffHz * tune, 8.0f, 0.45f * sampleRate);
        const float gTarget = std::tan(kPi * fc / sampleRate);
        if (first_) { g_ = gTarget; first_ = false; }
        gStep_ = (gTarget - g_) * (1.0f / kCtrl);
        if (slope24_) kRes_ = kRes24Base - (kRes24Base + 0.04f) * r;   // Butterworth -> slightly negative
        else kRes_ = 1.4142f - 1.4542f * r;                            // Butterworth -> slightly negative
        kA_ = slope24_ ? (kRes_ > kStageAMinDamp ? kRes_ : kStageAMinDamp) : kRes24Base;
        passGain_ = (slope24_ && type_ == FT_LP) ? 1.0f - kPassLoss24 * clampv(1.25f * r, 0.0f, 1.0f) : 1.0f;
        bpGain_ = clampv(kRes_, 0.3f, 2.0f);   // unity band-pass peak at low resonance, growing as Q rises
    }

    inline float process(float x)
    {
        g_ += gStep_;
        if (g_ < 1e-4f) g_ = 1e-4f;
        float lp, bp, hp;
        if (!slope24_) {
            b_.tick(x, g_, kRes_, true, lp, bp, hp);
            return type_ == FT_LP ? lp : (type_ == FT_BP ? bp * bpGain_ : hp);
        }
        a_.tick(x, g_, kA_, false, lp, bp, hp);
        const float mid = type_ == FT_LP ? lp : (type_ == FT_BP ? bp * kA_ : hp);
        b_.tick(mid, g_, kRes_, true, lp, bp, hp);
        return type_ == FT_LP ? lp * passGain_ : (type_ == FT_BP ? bp * bpGain_ : hp);
    }

    void flush() { a_.flush(); b_.flush(); }
    void reset() { a_.reset(); b_.reset(); first_ = true; gStep_ = 0.0f; }

    float debugState(int i) const { return i == 0 ? a_.ic1 : i == 1 ? a_.ic2 : i == 2 ? b_.ic1 : b_.ic2; }

private:
    SvfStage a_, b_;
    float g_ = 0.1f, gStep_ = 0.0f, kRes_ = 1.4142f, kA_ = 1.4142f, bpGain_ = 1.0f, passGain_ = 1.0f;
    int type_ = FT_LP;
    bool slope24_ = true;
    bool first_ = true;
};

} // namespace tinyv
