// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV - the synth engine. The ONLY interface host wrappers (Move/Schwung now, VST3/CLAP later) talk to.
//
// Real-time contract: processBlock(), noteOn/Off(), controlChange(), pitchBend(), setParameter() and loadPatch() never
// allocate, lock or do I/O. All memory (voices, delay/reverb lines) is inside the object: create it once, outside the
// audio thread (it is ~1.4 MB, so heap or static storage, not the stack).
#pragma once

#include "Arpeggiator.h"
#include "Effects.h"
#include "TinyVPatch.h"
#include "Voice.h"

namespace tinyv {

class TinyVEngine final : private ArpSink {
public:
    static constexpr int MAX_VOICES = 8;
    static constexpr int kMaxBlock = 256;   // processBlock() accepts any size; it works in chunks of this many frames

    explicit TinyVEngine(float sampleRate = 44100.0f);

    void setSampleRate(float sampleRate);   // not real-time safe w.r.t. sound (resets the engine)
    void reset();                           // silence: voices, arp and FX tails

    // Parameters: normalized 0..1 (host-style) or plain units (see TinyVParams.h).
    void setParameter(int paramId, float normalizedValue);
    float getParameter(int paramId) const;
    void setParameterValue(int paramId, float plainValue);
    float getParameterValue(int paramId) const;

    // MIDI-style input. velocity 0..1 (0 = note off), cc value 0..1, pitch bend -1..1.
    void noteOn(int note, float velocity);
    void noteOff(int note);
    void controlChange(int cc, float value);
    void pitchBend(float value);
    void allNotesOff();                     // release everything (arp included)

    void processBlock(float* outL, float* outR, int numFrames);

    void loadPatch(const TinyVPatch& patch);
    void storePatch(TinyVPatch& patch) const;   // current parameters + name
    const char* patchName() const { return name_; }
    void setPatchName(const char* name);

    uint8_t activeVoiceMask() const;            // bit i = voice i sounding (for voice LEDs)
    int activeVoiceCount() const;

    // Test hook: number of denormal floats currently held anywhere in the DSP state (filters, envelopes, FX lines).
    int debugCountDenormals() const;

private:
    // ArpSink
    void arpNoteOn(int note, float velocity) override { playOn(note, velocity); }
    void arpNoteOff(int note) override { playOff(note); }

    void applyParam(int id, float plain);
    void updateDerived();
    void controlTick();
    void renderChunk(float* L, float* R, int n);

    void keyRelease(int note);
    void playOn(int note, float velocity);
    void playOff(int note);
    void releaseAllVoices();
    int unisonCount() const;
    void unisonSlot(int i, int u, float& detune, float& pan) const;
    int pickVoice(const bool* taken) const;
    float stepSamples(int divIndex) const;

    float sr_ = 44100.0f;
    float plain_[P_COUNT];
    bool dirty_ = true;
    char name_[kPatchNameLen + 1];

    Voice voices_[MAX_VOICES];
    VoiceParams vp_;
    uint32_t ageCounter_ = 0;

    // keyboard state
    bool keyHeld_[128] = {};
    bool sustainedKey_[128] = {};
    bool pedal_ = false;
    int monoStack_[16] = {};
    float monoVel_[16] = {};
    int monoCount_ = 0;
    float lastPitch_ = -1.0f;                // last played note (glide source)

    // controllers
    float bendTarget_ = 0.0f, bend_ = 0.0f;
    float wheelTarget_ = 0.0f, wheel_ = 0.0f;

    // free-running LFO phases (voices without key sync start from these, so they move together)
    float freeLfoPhase_[2] = { 0.0f, 0.0f };
    int ctrlLeft_ = kCtrl;

    Arpeggiator arp_;
    bool arpOn_ = false;
    int voiceMode_ = VM_POLY;
    int unison_ = 1;

    Distortion dist_;
    ShelfEq eq_;
    ModFx mod_;
    StereoDelay delay_;
    Reverb reverb_;
    AutoPan pan_;

    float volume_ = 0.5f, volumeTarget_ = 0.5f, volumeCoef_ = 0.001f;
    float mixL_[kMaxBlock];
    float mixR_[kMaxBlock];
};

} // namespace tinyv
