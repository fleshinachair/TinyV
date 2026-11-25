// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV - band-limited oscillator (sine / triangle / saw / variable-width pulse) with hard sync.
//
// Naive waveforms plus 2-point polynomial BLEP (steps) and BLAMP (slope corners) corrections. The oscillator output runs
// one sample late so a discontinuity can correct the sample before it as well as the sample after it; this is what makes
// hard-sync resets (which cannot be predicted) band-limited too. Per-sample cost is a handful of multiplies.
// A negative phase increment runs the waveform backwards (through-zero FM), with the corrections mirrored.
// The triangle is scaled so its fundamental matches the sine (black-box measured on a K-Station: +2 dB vs a unit triangle).
// Phase conventions follow the K-Station too (it matters for hard sync and for oscillators reset together): the saw
// rises from -1, the sine starts downwards, and the pulse is low first and high for the last `pw` of the cycle.
#pragma once

#include "DspUtil.h"
#include "TinyVParams.h"

namespace tinyv {

constexpr float kTriAmp = 1.26f;

class BlepOscillator {
public:
    void setWave(int w) { wave_ = w; }
    // Modulated pulse width wraps around (1.1 -> 0.1), as on the K-Station, then stays clear of the 0 / 1 edges.
    void setPulseWidth(float pw) { pw_ = clampv(pw - std::floor(pw), 0.01f, 0.99f); }

    void reset(float phase)
    {
        phase_ = phase - std::floor(phase);
        held_ = naive(phase_);
        wrapped = false;
        wrapD = 0.0f;
    }

    // Advances one sample with phase increment dt (cycles/sample). syncD >= 0 means a hard-sync reset happened syncD
    // samples before this sample (0 <= syncD < 1). Returns the band-limited output (one sample late).
    // After the call `wrapped` / `wrapD` describe this oscillator's own cycle wrap, for slaving another oscillator.
    float tick(float dt, float syncD = -1.0f)
    {
        dt = clampv(dt, -0.45f, 0.45f);
        float before = 0.0f, after = 0.0f;
        const float p0 = phase_;
        wrapped = false;

        if (syncD >= 0.0f && dt > 0.0f) {
            // Run freely up to the reset instant, then jump to phase 0.
            const float pInst = p0 + dt * (1.0f - syncD);
            segmentEvents(p0, pInst, p0 + dt, dt, before, after);
            const float pInstW = pInst >= 1.0f ? pInst - 1.0f : pInst;
            blepResidual(naive(0.0f) - naive(pInstW), syncD, before, after);
            phase_ = dt * syncD;
            // A pulse wider than 1 - the post-reset fragment also rises inside this sample.
            if (wave_ == OW_PULSE && 1.0f - pw_ < phase_) blepResidual(2.0f, (phase_ - (1.0f - pw_)) / dt, before, after);
        } else if (dt >= 0.0f) {
            const float p1 = p0 + dt;
            segmentEvents(p0, p1, p1, dt, before, after);
            phase_ = p1 >= 1.0f ? p1 - 1.0f : p1;
            if (p1 >= 1.0f) { wrapped = true; wrapD = dt > 0.0f ? phase_ / dt : 0.0f; }
        } else {   // running backwards
            const float p1 = p0 + dt;
            reverseEvents(p0, p1, dt, before, after);
            phase_ = p1 < 0.0f ? p1 + 1.0f : p1;
        }

        const float out = held_ + before;
        held_ = naive(phase_) + after;
        return out;
    }

    float phase() const { return phase_; }

    bool wrapped = false;
    float wrapD = 0.0f;

private:
    float naive(float p) const
    {
        switch (wave_) {
        case OW_SINE: return -sinTurns(p);
        case OW_TRI: return kTriAmp * (p < 0.5f ? 4.0f * p - 1.0f : 3.0f - 4.0f * p);
        case OW_SAW: return 2.0f * p - 1.0f;
        default: return (p >= 1.0f - pw_ ? 1.0f : -1.0f) - (2.0f * pw_ - 1.0f);   // DC-centred pulse, high at the end
        }
    }

    // Discontinuities between unwrapped phases pa (exclusive) and pb (inclusive). pNow is the unwrapped phase the
    // oscillator would have at the current sample; an event at phase pe happened (pNow - pe) / dt samples ago.
    void segmentEvents(float pa, float pb, float pNow, float dt, float& before, float& after) const
    {
        if (dt <= 0.0f) return;
        const float inv = 1.0f / dt;
        auto ago = [&](float pe) { return clampv((pNow - pe) * inv, 0.0f, 0.99999f); };
        switch (wave_) {
        case OW_SAW:
            if (pb >= 1.0f) blepResidual(-2.0f, ago(1.0f), before, after);
            break;
        case OW_PULSE: {
            const float q = 1.0f - pw_;   // rising edge
            if (pa < q && pb >= q) blepResidual(2.0f, ago(q), before, after);
            if (pb >= 1.0f) blepResidual(-2.0f, ago(1.0f), before, after);
            if (pb >= 1.0f + q) blepResidual(2.0f, ago(1.0f + q), before, after);
            break;
        }
        case OW_TRI:
            if (pa < 0.5f && pb >= 0.5f) blampResidual(-8.0f * kTriAmp * dt, ago(0.5f), before, after);
            if (pb >= 1.0f) blampResidual(8.0f * kTriAmp * dt, ago(1.0f), before, after);
            if (pb >= 1.5f) blampResidual(-8.0f * kTriAmp * dt, ago(1.5f), before, after);
            break;
        default: break;
        }
    }

    // The same for a negative increment: phase falls from pa (exclusive) to pb (inclusive, may be below 0).
    void reverseEvents(float pa, float pb, float dt, float& before, float& after) const
    {
        const float adt = -dt;
        const float inv = 1.0f / adt;
        auto ago = [&](float pe) { return clampv((pe - pb) * inv, 0.0f, 0.99999f); };
        switch (wave_) {
        case OW_SAW:
            if (pb < 0.0f) blepResidual(2.0f, ago(0.0f), before, after);
            break;
        case OW_PULSE: {
            const float q = 1.0f - pw_;
            if (pa >= q && pb < q) blepResidual(-2.0f, ago(q), before, after);
            if (pb < 0.0f) blepResidual(2.0f, ago(0.0f), before, after);
            if (pb < q - 1.0f) blepResidual(-2.0f, ago(q - 1.0f), before, after);
            break;
        }
        case OW_TRI:
            if (pa >= 0.5f && pb < 0.5f) blampResidual(-8.0f * kTriAmp * adt, ago(0.5f), before, after);
            if (pb < 0.0f) blampResidual(8.0f * kTriAmp * adt, ago(0.0f), before, after);
            break;
        default: break;
        }
    }

    int wave_ = OW_SAW;
    float pw_ = 0.5f;
    float phase_ = 0.0f;
    float held_ = 0.0f;
};

} // namespace tinyv
