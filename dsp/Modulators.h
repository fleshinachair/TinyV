// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV - exponential ADSR envelope and LFO.
#pragma once

#include "DspUtil.h"
#include "TinyVParams.h"

namespace tinyv {

// Normalized 0..1 time knob -> seconds: 0.5 ms .. 45 s, exponential (fine resolution for snappy settings). The top
// end covers the K-Station's longest settings (black-box measured: ~43 s decay/release T60, ~16 s attack at knob 127).
inline float envTimeSeconds(float x) { return 0.0005f * std::pow(90000.0f, clampv(x, 0.0f, 1.0f)); }

struct EnvCoefs {
    float attack = 0.01f;    // per-sample approach coefficient towards the overshoot target
    float decay = 0.999f;    // per-sample multiplier of the distance to sustain
    float sustain = 0.8f;
    float release = 0.999f;  // per-sample multiplier

    void compute(float a, float d, float s, float r, float sampleRate)
    {
        // Attack is an RC charge towards 1.25 that is cut off at 1.0: the analog "snap" (reaches 1.0 in `ta`).
        const float ta = envTimeSeconds(a);
        attack = 1.0f - std::exp(-1.6094f / (ta * sampleRate));   // ln(1.25 / 0.25)
        // Decay / release times are to -60 dB.
        decay = std::exp(-6.9078f / (envTimeSeconds(d) * sampleRate));
        release = std::exp(-6.9078f / (std::fmax(envTimeSeconds(r), 0.002f) * sampleRate));
        sustain = clampv(s, 0.0f, 1.0f);
    }
};

class Envelope {
public:
    enum Stage : uint8_t { Idle, Attack, Decay, Release };

    // Starts the attack from the current level (no click when a sounding voice is retriggered).
    void trigger() { stage_ = Attack; }
    void triggerFromZero() { level_ = 0.0f; stage_ = Attack; }
    void release() { if (stage_ != Idle) stage_ = Release; }
    void kill() { stage_ = Idle; level_ = 0.0f; }

    inline float tick(const EnvCoefs& c)
    {
        switch (stage_) {
        case Attack:
            level_ += (1.25f - level_) * c.attack;
            if (level_ >= 1.0f) { level_ = 1.0f; stage_ = Decay; }
            break;
        case Decay:
            level_ = c.sustain + (level_ - c.sustain) * c.decay;
            if (c.sustain < 1e-4f && level_ < 1e-5f) { level_ = 0.0f; stage_ = Idle; }
            break;
        case Release:
            level_ *= c.release;
            if (level_ < 1e-5f) { level_ = 0.0f; stage_ = Idle; }
            break;
        default: break;
        }
        return level_;
    }

    bool active() const { return stage_ != Idle; }
    bool releasing() const { return stage_ == Release; }
    float level() const { return level_; }
    Stage stage() const { return stage_; }

private:
    float level_ = 0.0f;
    Stage stage_ = Idle;
};

// Control-rate LFO. Output -1..1. `advance` is called once per control tick with the phase increment for that tick.
class Lfo {
public:
    void reset(float phase, Rng& rng)
    {
        phase_ = phase - std::floor(phase);
        sh_ = rng.bipolar();
    }

    inline float advance(int wave, float inc, Rng& rng)
    {
        phase_ += inc;
        if (phase_ >= 1.0f) {
            phase_ -= std::floor(phase_);
            sh_ = rng.bipolar();
        }
        switch (wave) {
        case LW_SINE: return sinTurns(phase_);
        case LW_TRI: return phase_ < 0.5f ? 4.0f * phase_ - 1.0f : 3.0f - 4.0f * phase_;
        case LW_SAW: return 2.0f * phase_ - 1.0f;
        case LW_SQUARE: return phase_ < 0.5f ? 1.0f : -1.0f;
        default: return sh_;
        }
    }

    float phase() const { return phase_; }

private:
    float phase_ = 0.0f;
    float sh_ = 0.0f;
};

// LFO rate knob 0..1 -> Hz: 0.02 .. 40 Hz, exponential.
// LFO rate 0..1 -> 0.01 .. 130 Hz, exponential.
inline float lfoRateHz(float x) { return 0.01f * std::pow(13000.0f, clampv(x, 0.0f, 1.0f)); }

// Modulation depth law shared by the envelope / LFO -> pitch and cutoff amounts: signed cube, so small settings give
// fine control and the top of the range reaches very wide sweeps (range in semitones is applied by the caller).
inline float modDepthCurve(float x) { return x * x * x; }

} // namespace tinyv
