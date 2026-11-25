// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV - stereo FX chain: distortion -> 2-band shelving EQ -> chorus/phaser -> delay -> reverb -> pan/auto-pan.
// Every buffer is a fixed-size member array (no allocation); all processing is in place on (L, R) blocks.
#pragma once

#include "DspUtil.h"

namespace tinyv {

// 1. Post-filter distortion: soft (tanh) or hard clip, one-pole tone control, level compensation.
class Distortion {
public:
    void set(float amount, int type, float tone, float sampleRate);
    void process(float* L, float* R, int n);
    void reset() { lp_[0] = lp_[1] = 0.0f; }
    int debugCountDenormals() const { return isDenormal(lp_[0]) + isDenormal(lp_[1]); }

private:
    float amount_ = 0.0f, pre_ = 1.0f, comp_ = 1.0f, wet_ = 0.0f, lpCoef_ = 1.0f;
    int hard_ = 0;
    float lp_[2] = { 0, 0 };
};

// Transposed direct form II biquad.
struct Biquad {
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    float z1[2] = { 0, 0 }, z2[2] = { 0, 0 };
    inline float tick(float x, int ch)
    {
        const float y = b0 * x + z1[ch];
        z1[ch] = b1 * x - a1 * y + z2[ch];
        z2[ch] = b2 * x - a2 * y;
        return y;
    }
    void flush() { for (int c = 0; c < 2; ++c) { z1[c] = flushTiny(z1[c]); z2[c] = flushTiny(z2[c]); } }
    void reset() { z1[0] = z1[1] = z2[0] = z2[1] = 0.0f; }
};

// 2. Low shelf (250 Hz) + high shelf (4 kHz), +-12 dB.
class ShelfEq {
public:
    void set(float lowDb, float highDb, float sampleRate);
    void process(float* L, float* R, int n);
    void reset() { low_.reset(); high_.reset(); }
    int debugCountDenormals() const;

private:
    Biquad low_, high_;
    bool lowOn_ = false, highOn_ = false;
};

// 3. Stereo BBD-style chorus (two modulated taps per side, darkened, with feedback) or 6-stage stereo phaser.
class ModFx {
public:
    static constexpr int kBuf = 4096;   // power of two; 13 ms max chorus delay even at 192 kHz
    void set(int mode, float rate, float depth, float feedback, float mix, float sampleRate);
    void process(float* L, float* R, int n);
    void reset();
    int debugCountDenormals() const;

private:
    int mode_ = 0;
    float sr_ = 44100.0f, rateHz_ = 0.5f, depth_ = 0.5f, feedback_ = 0.0f, mix_ = 0.5f;
    float phase_ = 0.0f;
    // chorus
    float buf_[2][kBuf] = {};
    int w_ = 0;
    float fbState_[2] = { 0, 0 }, wetLp_[2] = { 0, 0 };
    float lpCoef_ = 1.0f;
    // phaser
    float apZ_[2][6] = {};
    float apA_[2] = { 0, 0 };
    float phFb_[2] = { 0, 0 };
    int coefCounter_ = 0;
};

// 4. Stereo / ping-pong delay with high-frequency damping in the feedback path; tempo sync is resolved by the engine.
class StereoDelay {
public:
    static constexpr int kBuf = 131072;   // power of two: 2.97 s at 44.1 kHz
    // ratio: index into the left : right time ratios (see kDelayRatios); width 1 = lines to their own sides.
    void set(float mix, float seconds, float feedback, bool pingPong, float damp, int ratio, float width, float sampleRate);
    void process(float* L, float* R, int n);
    void reset();
    int debugCountDenormals() const;

private:
    float buf_[2][kBuf] = {};
    int w_ = 0;
    float mix_ = 0.0f, target_[2] = { 4410.0f, 4410.0f }, cur_[2] = { 4410.0f, 4410.0f }, smooth_ = 0.001f;
    float cross_ = 0.0f;      // 1 - width
    bool rightOff_ = false;
    float feedback_ = 0.0f, dampCoef_ = 1.0f;
    float lp_[2] = { 0, 0 };
    bool pingPong_ = false;
    bool first_ = true;
};

// 5. Algorithmic stereo reverb: 4 input diffusers into an 8-line feedback delay network (Householder matrix),
//    per-line damping, two slowly modulated lines.
class Reverb {
public:
    static constexpr int kLines = 8;
    static constexpr int kLineBuf = 8192;
    static constexpr int kDiff = 4;
    static constexpr int kDiffBuf = 1024;
    void set(float mix, float size, float damp, float sampleRate);
    void process(float* L, float* R, int n);
    void reset();
    int debugCountDenormals() const;

private:
    float line_[kLines][kLineBuf] = {};
    float diff_[kDiff][kDiffBuf] = {};
    int w_ = 0, dw_ = 0;
    float len_[kLines] = {}, lenTarget_[kLines] = {}, gain_[kLines] = {}, lp_[kLines] = {};
    int diffLen_[kDiff] = { 149, 113, 367, 263 };
    float mix_ = 0.0f, dampCoef_ = 1.0f;
    float modPhase_ = 0.0f, modInc_ = 0.0f;
    float sr_ = 44100.0f;
    bool first_ = true;
};

// 6. Pan position + LFO auto-pan (balance law: centre = unity on both sides).
class AutoPan {
public:
    void set(float pan, float depth, float rateHz, float sampleRate);
    void process(float* L, float* R, int n);
    void reset() { phase_ = 0.0f; }
    void syncPhase(float p) { phase_ = p - std::floor(p); }

private:
    float pan_ = 0.0f, depth_ = 0.0f, inc_ = 0.0f, phase_ = 0.0f;
    float gL_ = 1.0f, gR_ = 1.0f;
};

} // namespace tinyv
