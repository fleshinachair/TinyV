// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV - voice implementation. Allocation-free; all state lives in the Voice object.
#include "Voice.h"

namespace tinyv {

namespace {
// Velocity response (black-box measured on a K-Station): a cubic velocity curve. Positive depth scales from 1 at full
// velocity down to (1 - depth) at velocity 0; negative depth inverts it, so soft notes are louder / modulate more.
inline float velScale(float depth, float vel)
{
    const float c = vel * vel * vel;
    return depth >= 0.0f ? 1.0f - depth * (1.0f - c) : 1.0f + depth * c;
}
// LFO delay fades the LFO in linearly from this fraction of its depth (K-Station-like) to full over the delay time.
constexpr float kLfoFadeStart = 0.2f;
} // namespace

void Voice::init(int index, uint32_t seed)
{
    rng_.seed(seed * 2654435761u + static_cast<uint32_t>(index) * 40503u + 1u);
    for (int k = 0; k < 3; ++k) osc_[k].reset(rng_.unipolar());
    // Random detune pattern: fixed per voice slot (K-Station-like: the same offsets on every note of a voice; the first
    // slot leaves osc 1 in tune, as measured). Derived from the slot index only, so it is repeatable.
    {
        uint32_t h = static_cast<uint32_t>(index) * 2246822519u + 374761393u;
        for (int k = 0; k < 3; ++k) {
            h ^= h >> 15; h *= 2654435761u; h ^= h >> 13;
            randOff_[k] = static_cast<float>(h & 0xFFFFu) / 32767.5f - 1.0f;
        }
        if (index == 0) { randOff_[0] = 0.0f; randOff_[1] = 0.964f; randOff_[2] = -0.436f; }
    }
    filter_.reset();
    env1_.kill();
    env2_.kill();
    envFm_.kill();
    note = -1;
    gate = sustained = false;
    driftCounter_ = 0;
}

void Voice::setTargetNote(int n, bool glide, const VoiceParams& vp)
{
    target_ = static_cast<float>(n);
    const bool glideOn = vp.glideLinear ? vp.glideTicks >= 1.0f : vp.glideCoef < 1.0f;
    if (!glide || !glideOn) {
        pitch_ = target_;
        glideStep_ = 0.0f;
    } else if (vp.glideLinear) {
        glideStep_ = (target_ - pitch_) / vp.glideTicks;
    }
}

void Voice::start(int n, float velocity, float detuneSemis, float pan, float fromPitch, const VoiceParams& vp,
                  const float lfoPhase[2], int unisonIndex)
{
    const bool wasActive = active();
    note = n;
    gate = true;
    sustained = false;
    velocity_ = clampv(velocity, 0.0f, 1.0f);
    detune_ = detuneSemis;
    const float theta = (clampv(pan, -1.0f, 1.0f) + 1.0f) * (kPi * 0.25f);
    panL_ = std::cos(theta) * 1.41421356f;
    panR_ = std::sin(theta) * 1.41421356f;
    noteOffsetCents_ = rng_.bipolar();

    if (fromPitch >= 0.0f) pitch_ = fromPitch;
    setTargetNote(n, fromPitch >= 0.0f, vp);

    if (vp.oscReset) {
        // Unison voices start 20 degrees apart (black-box measured on a K-Station with keysync on).
        for (int k = 0; k < 3; ++k) osc_[k].reset(vp.oscPhase + static_cast<float>(unisonIndex) * (20.0f / 360.0f));
    } else if (!wasActive) {
        for (int k = 0; k < 3; ++k) osc_[k].reset(rng_.unipolar());   // free-running analog feel, decorrelated unison
    }
    for (int i = 0; i < 2; ++i) {
        lfo_[i].reset(vp.lfoKeysync[i] ? 0.0f : lfoPhase[i], rng_);
        lfoFade_[i] = vp.lfoDelayInc[i] >= 1.0f ? 1.0f : 0.0f;
    }
    if (!wasActive) {
        filter_.reset();
        env1_.triggerFromZero();
        env2_.triggerFromZero();
        envFm_.triggerFromZero();
        env2Value_ = envFmValue_ = 0.0f;
    } else {                       // stolen / retriggered voice: continue from the current level, no click
        env1_.trigger();
        env2_.trigger();
        envFm_.trigger();
    }
    control(vp);
}

void Voice::legato(int n, float velocity, bool glide, bool retrigEnv1, bool retrigEnv2, const VoiceParams& vp)
{
    note = n;
    gate = true;
    sustained = false;
    velocity_ = clampv(velocity, 0.0f, 1.0f);
    setTargetNote(n, glide, vp);
    if (retrigEnv1 || !env1_.active()) env1_.trigger();
    if (retrigEnv2 || !env2_.active()) env2_.trigger();
    if (retrigEnv2 || !envFm_.active()) envFm_.trigger();
}

void Voice::release()
{
    gate = false;
    sustained = false;
    env1_.release();
    env2_.release();
    envFm_.release();
}

void Voice::kill()
{
    gate = false;
    sustained = false;
    note = -1;
    env1_.kill();
    env2_.kill();
    envFm_.kill();
    filter_.reset();
}

void Voice::control(const VoiceParams& vp)
{
    // Portamento
    if (vp.glideLinear) {
        if (glideStep_ != 0.0f) {
            pitch_ += glideStep_;
            if ((glideStep_ > 0.0f && pitch_ >= target_) || (glideStep_ < 0.0f && pitch_ <= target_)) {
                pitch_ = target_;
                glideStep_ = 0.0f;
            }
        } else {
            pitch_ = target_;
        }
    } else {
        pitch_ += (target_ - pitch_) * vp.glideCoef;
    }

    // LFOs with delayed fade-in
    float lfo[2];
    for (int i = 0; i < 2; ++i) {
        lfo[i] = lfo_[i].advance(vp.lfoWave[i], vp.lfoInc[i], rng_);
        if (lfoFade_[i] < 1.0f) lfoFade_[i] = std::fmin(1.0f, lfoFade_[i] + vp.lfoDelayInc[i]);
        lfo[i] *= kLfoFadeStart + (1.0f - kLfoFadeStart) * lfoFade_[i];
    }

    // VCO drift: each oscillator wanders slowly towards a new random target every 0.3 - 0.9 s
    if (--driftCounter_ <= 0) {
        driftCounter_ = 1600 + static_cast<int>(rng_.next() % 3200u);
        for (int k = 0; k < 3; ++k) driftTarget_[k] = rng_.bipolar();
    }
    for (int k = 0; k < 3; ++k) drift_[k] += (driftTarget_[k] - drift_[k]) * 0.0015f;

    const float e2 = env2Value_ * velScale(vp.env2Vel, velocity_);
    const float driftSemis = vp.driftCents * 0.01f;
    const float base = pitch_ + detune_ + vp.pitchMod + lfo[0] * vp.vibSemis + noteOffsetCents_ * driftSemis * 0.5f;
    const float invSr = 1.0f / vp.sampleRate;
    for (int k = 0; k < 3; ++k) {
        const VoiceParams::Osc& o = vp.osc[k];
        const float p = clampv(base + o.pitch + lfo[0] * o.lfoPitch + e2 * o.envPitch + drift_[k] * driftSemis
                               + randOff_[k] * vp.randDetuneSemis, -24.0f, 150.0f);
        dt_[k] = noteToHz(p) * invSr;
        osc_[k].setWave(o.wave);
        osc_[k].setPulseWidth(o.pw + o.pwmLfo * lfo[1] + o.pwmEnv * e2);
    }
    // FM index = peak deviation / carrier frequency (K-Station-like range, through zero). The FM envelope adds to the
    // static amount in squared terms (black-box measured on a K-Station: env depth d adds what amount d alone gives).
    const float envFm = envFmValue_ * velScale(vp.fmVel, velocity_);
    const float fmSq = vp.fmAmount * vp.fmAmount + (vp.fmEnv >= 0.0f ? 1.0f : -1.0f) * vp.fmEnv * vp.fmEnv * envFm;
    fmIndex_ = clampv(fmSq, 0.0f, 1.0f) * 25.5f;

    float cut = vp.cutoffNote + vp.keyTrack * (pitch_ - 60.0f) + vp.filterVelSemis * (velocity_ - 1.0f)
              + vp.filterEnvSemis * e2 + vp.filterLfoSemis * lfo[1] + vp.wheelCutoffSemis + drift_[0] * vp.driftCents * 0.03f;
    cut = clampv(cut, 0.0f, 140.0f);
    filter_.setMode(vp.filterType, vp.filterSlope);
    filter_.setTarget(noteToHz(cut), vp.resonance, vp.sampleRate);
    filter_.flush();

    ampGain_ = velScale(vp.env1Vel, velocity_) * vp.voiceGain;
}

void Voice::render(const VoiceParams& vp, float* outL, float* outR, int n)
{
    const float l1 = vp.osc[0].level, l2 = vp.osc[1].level, l3 = vp.osc[2].level;
    const float nl = vp.noiseLevel, rl = vp.ringLevel;
    const bool need1 = l1 > 0.0f || rl > 0.0f || vp.sync;
    const bool need2 = l2 > 0.0f || rl > 0.0f || (l3 > 0.0f && fmIndex_ > 0.0f);
    const bool need3 = l3 > 0.0f;
    const bool pink = vp.noiseType != 0;

    for (int i = 0; i < n; ++i) {
        const float e1 = env1_.tick(vp.env1);
        env2Value_ = env2_.tick(vp.env2);
        if (vp.fmEnv != 0.0f) envFmValue_ = envFm_.tick(vp.envFm);

        const float s1 = need1 ? osc_[0].tick(dt_[0]) : 0.0f;
        const float syncD = (vp.sync && osc_[0].wrapped) ? osc_[0].wrapD : -1.0f;
        const float s2 = need2 ? osc_[1].tick(dt_[1], syncD) : 0.0f;
        const float s3 = need3 ? osc_[2].tick(dt_[2] * (1.0f + fmIndex_ * s2)) : 0.0f;

        float x = s1 * l1 + s2 * l2 + s3 * l3;
        if (nl > 0.0f) {
            float w = rng_.bipolar();
            if (pink) {   // economy pink filter (3 leaky integrators), roughly -3 dB/oct
                pink_[0] = 0.99765f * pink_[0] + w * 0.0990460f;
                pink_[1] = 0.96300f * pink_[1] + w * 0.2965164f;
                pink_[2] = 0.57000f * pink_[2] + w * 1.0526913f;
                w = (pink_[0] + pink_[1] + pink_[2] + w * 0.1848f) * 0.22f;
            }
            x += w * nl;
        }
        if (rl > 0.0f) x += s1 * s2 * rl;
        if (vp.driveOn) x = fastTanh(x * vp.driveGain) * vp.driveComp;

        const float y = filter_.process(x) * e1 * ampGain_;
        outL[i] += y * panL_;
        outR[i] += y * panR_;
    }
    for (int k = 0; k < 3; ++k) pink_[k] = flushTiny(pink_[k]);
}

int Voice::debugCountDenormals() const
{
    int c = 0;
    for (int i = 0; i < 4; ++i) c += isDenormal(filter_.debugState(i)) ? 1 : 0;
    for (int k = 0; k < 3; ++k) c += isDenormal(pink_[k]) ? 1 : 0;
    c += isDenormal(env1_.level()) ? 1 : 0;
    c += isDenormal(env2_.level()) ? 1 : 0;
    c += isDenormal(env2Value_) ? 1 : 0;
    c += isDenormal(envFm_.level()) ? 1 : 0;
    return c;
}

} // namespace tinyv
