// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV - tempo-synced arpeggiator (Up, Down, Up/Down, Up/Down 2, Random, Played, Chord; 1-4 octaves; gate length).
//
// Sample accurate: the engine asks samplesToNextEvent(), renders exactly up to it, then calls advance(), which fires the
// step / gate events through ArpSink. A gate of 100 % ties notes: the next note starts before the previous one ends, so
// mono/legato patches glide between arp steps.
#pragma once

#include "DspUtil.h"
#include "TinyVParams.h"

namespace tinyv {

class ArpSink {
public:
    virtual void arpNoteOn(int note, float velocity) = 0;
    virtual void arpNoteOff(int note) = 0;

protected:
    ~ArpSink() = default;
};

class Arpeggiator {
public:
    static constexpr int kMaxKeys = 16;
    static constexpr int kNever = 1 << 30;

    void reset();
    void setParams(int mode, int octaves, double stepSamples, float gate);

    void keyDown(int note, float velocity);
    void keyUp(int note, ArpSink& sink);
    void stop(ArpSink& sink);                 // releases sounding notes and forgets held keys

    bool running() const { return running_; }
    int samplesToNextEvent() const;
    void advance(int samples, ArpSink& sink);  // fires events that are due after `samples`
    void fireDue(ArpSink& sink);               // fires events due now (counter <= 0)

private:
    void step(ArpSink& sink);
    void releaseSounding(ArpSink& sink);
    int buildSequence(int* out, float* vel) const;   // notes (octaves applied) + their keys' velocities; returns length
    int position(int len);                           // which of them this step plays

    int keys_[kMaxKeys] = {};
    float vel_[kMaxKeys] = {};
    int nKeys_ = 0;

    int sounding_[kMaxKeys * 4] = {};
    int nSounding_ = 0;

    int mode_ = AM_UP, octaves_ = 1;
    double stepSamples_ = 5512.5;
    float gate_ = 0.5f;

    bool running_ = false;
    double toStep_ = 0.0;      // samples until the next step
    double toGateOff_ = 0.0;   // samples until the current step's notes end (when not tied)
    bool gateOpen_ = false;
    uint32_t stepCount_ = 0;   // steps since the arpeggio started
    Rng rng_;
};

} // namespace tinyv
