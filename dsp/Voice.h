// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV - one synth voice: 3 oscillators (sync, FM, ring), noise, drive, multimode filter, 2 envelopes, 2 LFOs.
#pragma once

#include "DspUtil.h"
#include "Filter.h"
#include "Modulators.h"
#include "Oscillator.h"

namespace tinyv {

// Everything a voice needs from the parameter set, precomputed by the engine (shared by all voices, read-only here).
struct VoiceParams {
    struct Osc {
        int wave = OW_SAW;
        float pitch = 0.0f;      // octave*12 + semitone + cents/100
        float pw = 0.5f;
        float pwmLfo = 0.0f;     // pulse-width deviation per unit LFO2
        float pwmEnv = 0.0f;     // pulse-width deviation per unit env2
        float lfoPitch = 0.0f;   // semitones per unit LFO1
        float envPitch = 0.0f;   // semitones per unit env2
        float level = 0.0f;
    } osc[3];

    bool sync = false;
    float fmAmount = 0.0f, fmEnv = 0.0f, fmVel = 0.0f;
    float noiseLevel = 0.0f, ringLevel = 0.0f;
    int noiseType = 0;

    float driveGain = 1.0f, driveComp = 1.0f;
    bool driveOn = false;
    int filterType = FT_LP, filterSlope = 1;
    float cutoffNote = 100.0f, resonance = 0.0f, keyTrack = 0.5f;
    float filterVelSemis = 0.0f, filterEnvSemis = 0.0f, filterLfoSemis = 0.0f;

    EnvCoefs env1, env2, envFm;
    float env1Vel = 0.0f, env2Vel = 0.0f;

    int lfoWave[2] = { LW_TRI, LW_TRI };
    float lfoInc[2] = { 0.0f, 0.0f };          // cycles per control tick
    float lfoDelayInc[2] = { 1.0f, 1.0f };     // fade-in increment per control tick (1 = no delay)
    bool lfoKeysync[2] = { false, false };

    bool glideLinear = false;
    float glideCoef = 1.0f;                    // exponential: per control tick
    float glideTicks = 0.0f;                   // linear: control ticks for the whole glide

    float driftCents = 0.0f;
    float randDetuneSemis = 0.0f;   // random detune: offset per voice slot / oscillator at full pattern
    float pitchMod = 0.0f;                     // pitch bend, semitones (engine-smoothed)
    float vibSemis = 0.0f;                     // mod wheel vibrato depth (LFO1), semitones
    float wheelCutoffSemis = 0.0f;
    float voiceGain = 0.25f;
    bool oscReset = false;
    float oscPhase = 0.0f;   // start phase (cycles) when oscReset
    float sampleRate = 44100.0f;
};

class Voice {
public:
    void init(int index, uint32_t seed);

    // Starts a note. `fromPitch` < 0 means no glide. lfoPhase: the engine's free-running phases (used without keysync).
    void start(int note, float velocity, float detuneSemis, float pan, float fromPitch, const VoiceParams& vp,
               const float lfoPhase[2], int unisonIndex = 0);
    // Mono/legato pitch change of a sounding voice (no oscillator reset); envelopes retrigger only when asked.
    void legato(int note, float velocity, bool glide, bool retrigEnv1, bool retrigEnv2, const VoiceParams& vp);
    void release();
    void kill();

    void control(const VoiceParams& vp);                              // once per kCtrl samples
    void render(const VoiceParams& vp, float* outL, float* outR, int n);

    bool active() const { return env1_.active(); }
    bool releasing() const { return env1_.releasing(); }
    float level() const { return env1_.level(); }
    float currentPitch() const { return pitch_; }

    int note = -1;          // MIDI note this voice is assigned to
    bool gate = false;      // key (or arp) is holding the note
    bool sustained = false; // released while the sustain pedal was down
    uint32_t age = 0;       // allocation order, for stealing

    int debugCountDenormals() const;

private:
    void setTargetNote(int n, bool glide, const VoiceParams& vp);

    BlepOscillator osc_[3];
    MultimodeFilter filter_;
    Envelope env1_, env2_, envFm_;
    Lfo lfo_[2];
    Rng rng_;

    float velocity_ = 1.0f;
    float detune_ = 0.0f;
    float panL_ = 1.0f, panR_ = 1.0f;
    float pitch_ = 60.0f, target_ = 60.0f, glideStep_ = 0.0f;
    float noteOffsetCents_ = 0.0f;              // per-note static drift offset
    float drift_[3] = { 0, 0, 0 }, driftTarget_[3] = { 0, 0, 0 };
    float randOff_[3] = { 0, 0, 0 };   // fixed detune pattern of this voice slot, -1..1 (scaled by randDetuneCents)
    int driftCounter_ = 0;
    float lfoFade_[2] = { 1.0f, 1.0f };

    // control-rate results used by render()
    float dt_[3] = { 0, 0, 0 };
    float fmIndex_ = 0.0f;
    float ampGain_ = 1.0f;
    float env2Value_ = 0.0f;
    float envFmValue_ = 0.0f;
    float pink_[3] = { 0, 0, 0 };
};

} // namespace tinyv
