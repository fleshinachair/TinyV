// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV - FX chain implementation (original code).
#include "Effects.h"

namespace tinyv {

// ---------------------------------------------------------------------------------------------------------------------
// Distortion
void Distortion::set(float amount, int type, float tone, float sampleRate)
{
    amount_ = clampv(amount, 0.0f, 1.0f);
    hard_ = type;
    pre_ = 1.0f + amount_ * amount_ * 40.0f;
    comp_ = 1.0f / std::sqrt(pre_);   // keeps a driven signal near the clean level instead of jumping to full scale
    wet_ = std::fmin(1.0f, amount_ * 4.0f);   // small amounts blend in rather than switching on abruptly
    lpCoef_ = onePoleLpCoef(800.0f * std::pow(25.0f, clampv(tone, 0.0f, 1.0f)), sampleRate);
}

void Distortion::process(float* L, float* R, int n)
{
    if (amount_ <= 0.0f) return;
    float* ch[2] = { L, R };
    for (int c = 0; c < 2; ++c) {
        float* x = ch[c];
        float lp = lp_[c];
        for (int i = 0; i < n; ++i) {
            const float in = x[i];
            const float d = in * pre_;
            const float y = hard_ ? clampv(d, -1.0f, 1.0f) : fastTanh(d);
            lp += (y - lp) * lpCoef_;
            x[i] = in + (lp * comp_ - in) * wet_;
        }
        lp_[c] = flushTiny(lp);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Shelving EQ (RBJ cookbook shelf formulas, slope S = 1)
static void shelfCoefs(Biquad& b, bool high, float db, float f0, float sr)
{
    const float A = std::pow(10.0f, db / 40.0f);
    const float w0 = kTwoPi * f0 / sr;
    const float cw = std::cos(w0), sw = std::sin(w0);
    const float alpha = sw * 0.5f * 1.41421356f;
    const float sA = 2.0f * std::sqrt(A) * alpha;
    float b0, b1, b2, a0, a1, a2;
    if (!high) {
        b0 = A * ((A + 1) - (A - 1) * cw + sA);
        b1 = 2 * A * ((A - 1) - (A + 1) * cw);
        b2 = A * ((A + 1) - (A - 1) * cw - sA);
        a0 = (A + 1) + (A - 1) * cw + sA;
        a1 = -2 * ((A - 1) + (A + 1) * cw);
        a2 = (A + 1) + (A - 1) * cw - sA;
    } else {
        b0 = A * ((A + 1) + (A - 1) * cw + sA);
        b1 = -2 * A * ((A - 1) + (A + 1) * cw);
        b2 = A * ((A + 1) + (A - 1) * cw - sA);
        a0 = (A + 1) - (A - 1) * cw + sA;
        a1 = 2 * ((A - 1) - (A + 1) * cw);
        a2 = (A + 1) - (A - 1) * cw - sA;
    }
    b.b0 = b0 / a0; b.b1 = b1 / a0; b.b2 = b2 / a0; b.a1 = a1 / a0; b.a2 = a2 / a0;
}

void ShelfEq::set(float lowDb, float highDb, float sampleRate)
{
    const bool lo = std::fabs(lowDb) > 0.05f, hi = std::fabs(highDb) > 0.05f;
    if (lo) shelfCoefs(low_, false, lowDb, 250.0f, sampleRate);
    if (hi) shelfCoefs(high_, true, highDb, 4000.0f, sampleRate);
    if (lo && !lowOn_) low_.reset();
    if (hi && !highOn_) high_.reset();
    lowOn_ = lo;
    highOn_ = hi;
}

void ShelfEq::process(float* L, float* R, int n)
{
    if (!lowOn_ && !highOn_) return;
    for (int i = 0; i < n; ++i) {
        float l = L[i], r = R[i];
        if (lowOn_) { l = low_.tick(l, 0); r = low_.tick(r, 1); }
        if (highOn_) { l = high_.tick(l, 0); r = high_.tick(r, 1); }
        L[i] = l;
        R[i] = r;
    }
    low_.flush();
    high_.flush();
}

int ShelfEq::debugCountDenormals() const
{
    int c = 0;
    for (int k = 0; k < 2; ++k)
        c += isDenormal(low_.z1[k]) + isDenormal(low_.z2[k]) + isDenormal(high_.z1[k]) + isDenormal(high_.z2[k]);
    return c;
}

// ---------------------------------------------------------------------------------------------------------------------
// Chorus / phaser
void ModFx::set(int mode, float rate, float depth, float feedback, float mix, float sampleRate)
{
    if (mode != mode_) reset();
    mode_ = mode;
    sr_ = sampleRate;
    rateHz_ = 0.05f * std::pow(800.0f, clampv(rate, 0.0f, 1.0f));   // 0.05 .. 40 Hz
    depth_ = clampv(depth, 0.0f, 1.0f);
    feedback_ = clampv(feedback, 0.0f, 1.0f);
    mix_ = clampv(mix, 0.0f, 1.0f);
    lpCoef_ = onePoleLpCoef(9000.0f, sampleRate);
}

void ModFx::reset()
{
    for (auto& b : buf_) for (float& s : b) s = 0.0f;
    for (auto& a : apZ_) for (float& s : a) s = 0.0f;
    fbState_[0] = fbState_[1] = wetLp_[0] = wetLp_[1] = phFb_[0] = phFb_[1] = 0.0f;
    w_ = 0;
    coefCounter_ = 0;
}

void ModFx::process(float* L, float* R, int n)
{
    if (mode_ == 0 || mix_ <= 0.0f) return;
    const float inc = rateHz_ / sr_;

    if (mode_ == 1) {   // chorus
        const float centre = 0.0075f * sr_;
        const float swing = depth_ * 0.0045f * sr_;
        const float fb = feedback_ * 0.7f;
        const int mask = kBuf - 1;
        for (int i = 0; i < n; ++i) {
            phase_ += inc;
            if (phase_ >= 1.0f) phase_ -= 1.0f;
            const float in[2] = { L[i], R[i] };
            float wet[2];
            for (int c = 0; c < 2; ++c) {
                buf_[c][w_] = in[c] + fbState_[c] * fb;
                float acc = 0.0f;
                for (int t = 0; t < 2; ++t) {   // two taps per side, 180 degrees apart; right side offset by 90 degrees
                    const float ph = phase_ + 0.25f * c + 0.5f * t;
                    const float tri = 2.0f * std::fabs(2.0f * (ph - std::floor(ph)) - 1.0f) - 1.0f;
                    const float d = centre + swing * tri;
                    const float rp = static_cast<float>(w_) - d;
                    const float fl = std::floor(rp);
                    const int i0 = static_cast<int>(fl) & mask;
                    const float fr = rp - fl;
                    acc += buf_[c][i0] + (buf_[c][(i0 + 1) & mask] - buf_[c][i0]) * fr;
                }
                acc *= 0.5f;
                wetLp_[c] += (acc - wetLp_[c]) * lpCoef_;   // BBD-style darkening
                fbState_[c] = wetLp_[c];
                wet[c] = wetLp_[c];
            }
            w_ = (w_ + 1) & mask;
            L[i] = in[0] * (1.0f - mix_ * 0.5f) + wet[0] * mix_;
            R[i] = in[1] * (1.0f - mix_ * 0.5f) + wet[1] * mix_;
        }
        for (int c = 0; c < 2; ++c) { fbState_[c] = flushTiny(fbState_[c]); wetLp_[c] = flushTiny(wetLp_[c]); }
        return;
    }

    // phaser
    const float fb = feedback_ * 0.85f;
    for (int i = 0; i < n; ++i) {
        phase_ += inc;
        if (phase_ >= 1.0f) phase_ -= 1.0f;
        if (coefCounter_-- <= 0) {
            coefCounter_ = 15;
            for (int c = 0; c < 2; ++c) {
                const float s = 0.5f + 0.5f * sinTurns(phase_ + 0.25f * c);
                const float f = 160.0f * std::exp2(depth_ * 4.8f * s);
                const float t = std::tan(kPi * clampv(f, 20.0f, 0.45f * sr_) / sr_);
                apA_[c] = (t - 1.0f) / (t + 1.0f);
            }
        }
        float* io[2] = { L, R };
        for (int c = 0; c < 2; ++c) {
            const float in = io[c][i];
            float x = in + phFb_[c] * fb;
            for (int s = 0; s < 6; ++s) {
                const float y = apA_[c] * x + apZ_[c][s];
                apZ_[c][s] = x - apA_[c] * y;
                x = y;
            }
            phFb_[c] = x;
            io[c][i] = (in + x * mix_) / (1.0f + mix_ * 0.5f);
        }
    }
    for (int c = 0; c < 2; ++c) {
        phFb_[c] = flushTiny(phFb_[c]);
        for (int s = 0; s < 6; ++s) apZ_[c][s] = flushTiny(apZ_[c][s]);
    }
}

int ModFx::debugCountDenormals() const
{
    int c = 0;
    for (int k = 0; k < 2; ++k) {
        c += isDenormal(fbState_[k]) + isDenormal(wetLp_[k]) + isDenormal(phFb_[k]);
        for (int s = 0; s < 6; ++s) c += isDenormal(apZ_[k][s]);
        for (int i = 0; i < kBuf; ++i) c += isDenormal(buf_[k][i]);
    }
    return c;
}

// ---------------------------------------------------------------------------------------------------------------------
// Delay
void StereoDelay::set(float mix, float seconds, float feedback, bool pingPong, float damp, int ratio, float width,
                      float sampleRate)
{
    // Left : right time ratios (the longer side gets the set time); 1/Off silences the right line.
    static constexpr float kRatio[12][2] = { { 1, 1 }, { 4, 3 }, { 3, 4 }, { 3, 2 }, { 2, 3 }, { 2, 1 }, { 1, 2 },
                                             { 3, 1 }, { 1, 3 }, { 4, 1 }, { 1, 4 }, { 1, 1 } };
    const int r = ratio < 0 ? 0 : (ratio > 11 ? 11 : ratio);
    const float big = kRatio[r][0] > kRatio[r][1] ? kRatio[r][0] : kRatio[r][1];
    mix_ = clampv(mix, 0.0f, 1.0f);
    for (int c = 0; c < 2; ++c) {
        target_[c] = clampv(seconds * sampleRate * kRatio[r][c] / big, 1.0f, static_cast<float>(kBuf - 4));
        if (first_) cur_[c] = target_[c];
    }
    first_ = false;
    rightOff_ = r == 11;
    cross_ = 1.0f - clampv(width, 0.0f, 1.0f);
    feedback_ = clampv(feedback, 0.0f, 1.0f) * 0.95f;
    if (pingPong != pingPong_) { lp_[0] = lp_[1] = 0.0f; }
    pingPong_ = pingPong;
    dampCoef_ = onePoleLpCoef(18000.0f * std::pow(0.05f, clampv(damp, 0.0f, 1.0f)), sampleRate);
    smooth_ = onePoleCoef(0.08f, sampleRate);
}

void StereoDelay::reset()
{
    for (auto& b : buf_) for (float& s : b) s = 0.0f;
    lp_[0] = lp_[1] = 0.0f;
    w_ = 0;
    cur_[0] = target_[0];
    cur_[1] = target_[1];
}

void StereoDelay::process(float* L, float* R, int n)
{
    const int mask = kBuf - 1;
    for (int i = 0; i < n; ++i) {
        float rd[2];
        for (int c = 0; c < 2; ++c) {
            cur_[c] += (target_[c] - cur_[c]) * smooth_;   // tape-style glide on time changes, no clicks
            const float rp = static_cast<float>(w_) - cur_[c];
            const float fl = std::floor(rp);
            const int i0 = static_cast<int>(fl) & mask, i1 = (i0 + 1) & mask;
            const float fr = rp - fl;
            rd[c] = buf_[c][i0] + (buf_[c][i1] - buf_[c][i0]) * fr;
        }
        const float rl = rd[0];
        const float rr = rightOff_ ? 0.0f : rd[1];
        lp_[0] += (rl - lp_[0]) * dampCoef_;
        lp_[1] += (rr - lp_[1]) * dampCoef_;
        const float xl = L[i], xr = R[i];
        float inL, inR;
        if (pingPong_) {
            inL = (xl + xr) * 0.5f + lp_[1] * feedback_;
            inR = lp_[0] * feedback_;
        } else {
            inL = xl + lp_[0] * feedback_;
            inR = xr + lp_[1] * feedback_;
        }
        buf_[0][w_] = flushTiny(clampv(inL, -4.0f, 4.0f));
        buf_[1][w_] = flushTiny(clampv(inR, -4.0f, 4.0f));
        w_ = (w_ + 1) & mask;
        L[i] = xl + (rl + cross_ * rr) * mix_;
        R[i] = xr + (rr + cross_ * rl) * mix_;
    }
    lp_[0] = flushTiny(lp_[0]);
    lp_[1] = flushTiny(lp_[1]);
}

int StereoDelay::debugCountDenormals() const
{
    int c = isDenormal(lp_[0]) + isDenormal(lp_[1]);
    for (int k = 0; k < 2; ++k)
        for (int i = 0; i < kBuf; ++i) c += isDenormal(buf_[k][i]);
    return c;
}

// ---------------------------------------------------------------------------------------------------------------------
// Reverb
static const float kLineBase[Reverb::kLines] = { 1009, 1153, 1297, 1439, 1601, 1777, 1907, 2069 };   // samples @ 44.1k
static const float kInSign[Reverb::kLines] = { 1, -1, 1, -1, -1, 1, -1, 1 };

void Reverb::set(float mix, float size, float damp, float sampleRate)
{
    sr_ = sampleRate;
    const float s = clampv(size, 0.0f, 1.0f);
    // Wet make-up by size: the network's own output energy grows with the decay time; this keeps the wet level close
    // to a K-Station reverb at the same decay time (black-box measured: its wet level changes only gently with decay).
    static constexpr float kMakeupDb[11] = { 20.0f, 18.5f, 15.8f, 9.9f, 6.8f, 5.0f, 3.5f, 2.1f, 1.6f, 2.4f, 2.4f };   // size 0 .. 1
    const float fi = s * 10.0f;
    const int ii = fi >= 10.0f ? 9 : static_cast<int>(fi);
    const float makeupDb = kMakeupDb[ii] + (kMakeupDb[ii + 1] - kMakeupDb[ii]) * (fi - static_cast<float>(ii));
    mix_ = clampv(mix, 0.0f, 1.0f) * std::pow(10.0f, makeupDb / 20.0f);
    const float scale = (0.5f + s) * sampleRate / 44100.0f;
    const float rt60 = 0.4f + s * s * 7.6f;
    for (int i = 0; i < kLines; ++i) {
        lenTarget_[i] = clampv(kLineBase[i] * scale, 16.0f, static_cast<float>(kLineBuf - 16));
        gain_[i] = std::pow(10.0f, -3.0f * lenTarget_[i] / (rt60 * sampleRate));
        if (first_) len_[i] = lenTarget_[i];
    }
    static const int kDiffBase[kDiff] = { 149, 113, 367, 263 };
    for (int d = 0; d < kDiff; ++d)
        diffLen_[d] = clampv(static_cast<int>(static_cast<float>(kDiffBase[d]) * sampleRate / 44100.0f), 8, kDiffBuf - 1);
    first_ = false;
    dampCoef_ = onePoleLpCoef(16000.0f * std::pow(0.06f, clampv(damp, 0.0f, 1.0f)), sampleRate);
    modInc_ = 0.7f / sampleRate;
}

void Reverb::reset()
{
    for (auto& l : line_) for (float& s : l) s = 0.0f;
    for (auto& d : diff_) for (float& s : d) s = 0.0f;
    for (float& v : lp_) v = 0.0f;
    w_ = dw_ = 0;
}

void Reverb::process(float* L, float* R, int n)
{
    if (mix_ <= 0.0f) return;   // tail is cut when the mix is at zero; lines are cleared on the next enable by decay
    const int lmask = kLineBuf - 1, dmask = kDiffBuf - 1;
    // Lengths glide towards their targets (size changes without zipper or pitch jumps)
    for (int i = 0; i < kLines; ++i) len_[i] += (lenTarget_[i] - len_[i]) * 0.05f;

    for (int s = 0; s < n; ++s) {
        modPhase_ += modInc_;
        if (modPhase_ >= 1.0f) modPhase_ -= 1.0f;
        const float mod = sinTurns(modPhase_) * 6.0f;

        // input diffusion
        float x = (L[s] + R[s]) * 0.5f;
        for (int d = 0; d < kDiff; ++d) {
            const float delayed = diff_[d][(dw_ - diffLen_[d]) & dmask];
            const float v = x + delayed * 0.62f;
            diff_[d][dw_] = v;
            x = delayed - v * 0.62f;
        }
        dw_ = (dw_ + 1) & dmask;

        float y[kLines];
        float sum = 0.0f;
        for (int i = 0; i < kLines; ++i) {
            const float len = len_[i] + ((i == 1) ? mod : (i == 5 ? -mod : 0.0f));
            const float rp = static_cast<float>(w_) - len;
            const float fl = std::floor(rp);
            const int i0 = static_cast<int>(fl) & lmask;
            const float fr = rp - fl;
            const float r = line_[i][i0] + (line_[i][(i0 + 1) & lmask] - line_[i][i0]) * fr;
            lp_[i] += (r - lp_[i]) * dampCoef_;
            y[i] = lp_[i] * gain_[i];
            sum += y[i];
        }
        sum *= 2.0f / kLines;   // Householder reflection: y - 2/N * sum(y)
        for (int i = 0; i < kLines; ++i) line_[i][w_] = flushTiny(y[i] - sum + x * kInSign[i] * 0.5f);
        w_ = (w_ + 1) & lmask;

        const float wl = (y[0] - y[2] + y[4] - y[6] + 0.5f * y[1]) * 0.45f;
        const float wr = (y[1] - y[3] + y[5] - y[7] + 0.5f * y[2]) * 0.45f;
        L[s] += wl * mix_;
        R[s] += wr * mix_;
    }
    for (float& v : lp_) v = flushTiny(v);
}

int Reverb::debugCountDenormals() const
{
    int c = 0;
    for (int i = 0; i < kLines; ++i) {
        c += isDenormal(lp_[i]);
        for (int k = 0; k < kLineBuf; ++k) c += isDenormal(line_[i][k]);
    }
    for (int d = 0; d < kDiff; ++d)
        for (int k = 0; k < kDiffBuf; ++k) c += isDenormal(diff_[d][k]);
    return c;
}

// ---------------------------------------------------------------------------------------------------------------------
// Pan / auto-pan
void AutoPan::set(float pan, float depth, float rateHz, float sampleRate)
{
    pan_ = clampv(pan, -1.0f, 1.0f);
    depth_ = clampv(depth, 0.0f, 1.0f);
    inc_ = rateHz / sampleRate;
}

void AutoPan::process(float* L, float* R, int n)
{
    int i = 0;
    while (i < n) {
        const int m = (n - i) < 16 ? (n - i) : 16;
        phase_ += inc_ * static_cast<float>(m);
        if (phase_ >= 1.0f) phase_ -= std::floor(phase_);
        const float p = clampv(pan_ + depth_ * sinTurns(phase_), -1.0f, 1.0f);
        // Linear pan law (black-box measured on a K-Station): the two sides always sum to the centre level, so a hard
        // pan is +6 dB on its side.
        const float tl = 1.0f - p;
        const float tr = 1.0f + p;
        const float sl = (tl - gL_) / static_cast<float>(m), sr = (tr - gR_) / static_cast<float>(m);
        for (int k = 0; k < m; ++k, ++i) {
            gL_ += sl;
            gR_ += sr;
            L[i] *= gL_;
            R[i] *= gR_;
        }
    }
}

} // namespace tinyv
