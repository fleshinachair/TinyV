// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV - band-limited oscillator (sine / triangle / saw / variable-width pulse) with hard sync.
//
// Naive waveforms plus 2-point polynomial BLEP (steps) and BLAMP (slope corners) corrections. The oscillator output runs
// one sample late so a discontinuity can correct the sample before it as well as the sample after it; this is what makes
// hard-sync resets (which cannot be predicted) band-limited too. Per-sample cost is a handful of multiplies.
#pragma once

#include "DspUtil.h"
#include "TinyVParams.h"

namespace tinyv {

class BlepOscillator {
public:
    void setWave(int w) { wave_ = w; }
    void setPulseWidth(float pw) { pw_ = clampv(pw, 0.02f, 0.98f); }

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
        dt = clampv(dt, 0.0f, 0.45f);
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
            // A pulse narrower than the post-reset fragment also falls inside this sample.
            if (wave_ == OW_PULSE && pw_ < phase_) blepResidual(-2.0f, (phase_ - pw_) / dt, before, after);
        } else {
            const float p1 = p0 + dt;
            segmentEvents(p0, p1, p1, dt, before, after);
            phase_ = p1 >= 1.0f ? p1 - 1.0f : p1;
            if (p1 >= 1.0f) { wrapped = true; wrapD = dt > 0.0f ? phase_ / dt : 0.0f; }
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
        case OW_SINE: return sinTurns(p);
        case OW_TRI: return p < 0.5f ? 4.0f * p - 1.0f : 3.0f - 4.0f * p;
        case OW_SAW: return 2.0f * p - 1.0f;
        default: return (p < pw_ ? 1.0f : -1.0f) - (2.0f * pw_ - 1.0f);   // DC-centred pulse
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
        case OW_PULSE:
            if (pa < pw_ && pb >= pw_) blepResidual(-2.0f, ago(pw_), before, after);
            if (pb >= 1.0f) blepResidual(2.0f, ago(1.0f), before, after);
            if (pb >= 1.0f + pw_) blepResidual(-2.0f, ago(1.0f + pw_), before, after);
            break;
        case OW_TRI:
            if (pa < 0.5f && pb >= 0.5f) blampResidual(-8.0f * dt, ago(0.5f), before, after);
            if (pb >= 1.0f) blampResidual(8.0f * dt, ago(1.0f), before, after);
            if (pb >= 1.5f) blampResidual(-8.0f * dt, ago(1.5f), before, after);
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
