// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV - arpeggiator implementation. Fixed-size arrays only.
#include "Arpeggiator.h"

namespace tinyv {

void Arpeggiator::reset()
{
    nKeys_ = nSounding_ = 0;
    running_ = gateOpen_ = false;
    stepCount_ = 0;
    toStep_ = toGateOff_ = 0.0;
    rng_.seed(0x51A7E5u);
}

void Arpeggiator::setParams(int mode, int octaves, double stepSamples, float gate)
{
    mode_ = clampv(mode, 0, kNumArpModes - 1);
    octaves_ = clampv(octaves, 1, 4);
    if (stepSamples < 16.0) stepSamples = 16.0;
    if (running_ && stepSamples != stepSamples_) {   // tempo / rate change: rescale the time left in this step
        toStep_ *= stepSamples / stepSamples_;
        toGateOff_ *= stepSamples / stepSamples_;
    }
    stepSamples_ = stepSamples;
    gate_ = clampv(gate, 0.05f, 1.0f);
}

void Arpeggiator::keyDown(int note, float velocity)
{
    for (int i = 0; i < nKeys_; ++i)
        if (keys_[i] == note) { vel_[i] = velocity; return; }
    if (nKeys_ == kMaxKeys) {   // drop the oldest key
        for (int i = 1; i < nKeys_; ++i) { keys_[i - 1] = keys_[i]; vel_[i - 1] = vel_[i]; }
        --nKeys_;
    }
    keys_[nKeys_] = note;
    vel_[nKeys_] = velocity;
    ++nKeys_;
    if (!running_) {             // first key: start on this sample, from the top of the pattern
        running_ = true;
        toStep_ = 0.0;
        stepCount_ = 0;
    }
}

void Arpeggiator::keyUp(int note, ArpSink& sink)
{
    for (int i = 0; i < nKeys_; ++i) {
        if (keys_[i] != note) continue;
        for (int j = i + 1; j < nKeys_; ++j) { keys_[j - 1] = keys_[j]; vel_[j - 1] = vel_[j]; }
        --nKeys_;
        break;
    }
    if (nKeys_ == 0 && running_) {
        releaseSounding(sink);
        running_ = false;
    }
}

void Arpeggiator::stop(ArpSink& sink)
{
    releaseSounding(sink);
    nKeys_ = 0;
    running_ = false;
}

void Arpeggiator::releaseSounding(ArpSink& sink)
{
    for (int i = 0; i < nSounding_; ++i) sink.arpNoteOff(sounding_[i]);
    nSounding_ = 0;
    gateOpen_ = false;
}

int Arpeggiator::samplesToNextEvent() const
{
    if (!running_) return kNever;
    double t = toStep_;
    if (gateOpen_ && toGateOff_ < t) t = toGateOff_;
    if (t <= 0.0) return 0;
    const double c = std::ceil(t);
    return c > kNever ? kNever : static_cast<int>(c);
}

void Arpeggiator::advance(int samples, ArpSink& sink)
{
    if (!running_) return;
    toStep_ -= samples;
    if (gateOpen_) toGateOff_ -= samples;
    fireDue(sink);
}

void Arpeggiator::fireDue(ArpSink& sink)
{
    if (!running_) return;
    if (gateOpen_ && toGateOff_ <= 0.0 && toGateOff_ < toStep_) releaseSounding(sink);
    while (running_ && toStep_ <= 0.0) {
        step(sink);
        toStep_ += stepSamples_;
    }
}

int Arpeggiator::buildSequence(int* out, float* vel) const
{
    int order[kMaxKeys];   // key slots in playing order
    const int n = nKeys_;
    for (int i = 0; i < n; ++i) order[i] = i;
    if (mode_ != AM_PLAYED) {   // ascending pitch order (insertion sort, n <= 16)
        for (int i = 1; i < n; ++i) {
            const int v = order[i];
            int j = i - 1;
            while (j >= 0 && keys_[order[j]] > keys_[v]) { order[j + 1] = order[j]; --j; }
            order[j + 1] = v;
        }
    }
    int len = 0;
    for (int o = 0; o < octaves_; ++o)
        for (int i = 0; i < n; ++i, ++len) {
            out[len] = keys_[order[i]] + 12 * o;
            vel[len] = vel_[order[i]];
        }
    return len;
}

// The position comes from the step count since the arpeggio started, not from the previous position: when keys are added
// or released the pattern carries on from the same count over the new note list.
int Arpeggiator::position(int len)
{
    const uint32_t s = stepCount_;
    const uint32_t n = static_cast<uint32_t>(len);
    switch (mode_) {
    case AM_DOWN: return len - 1 - static_cast<int>(s % n);
    case AM_UPDOWN: {   // end notes once
        if (len == 1) return 0;
        const int p = static_cast<int>(s % (2u * n - 2u));
        return p < len ? p : 2 * len - 2 - p;
    }
    case AM_UPDOWN2: {   // end notes twice
        const int p = static_cast<int>(s % (2u * n));
        return p < len ? p : 2 * len - 1 - p;
    }
    case AM_RANDOM: return static_cast<int>(rng_.next() % n);
    default: return static_cast<int>(s % n);   // Up, Played
    }
}

void Arpeggiator::step(ArpSink& sink)
{
    if (nKeys_ == 0) return;
    const bool tie = gate_ >= 0.999f;
    int prev[kMaxKeys * 4];
    int nPrev = 0;
    if (tie) {   // keep the old notes until the new ones have started
        for (int i = 0; i < nSounding_; ++i) prev[nPrev++] = sounding_[i];
        nSounding_ = 0;
    } else {
        releaseSounding(sink);
    }

    if (mode_ == AM_CHORD) {
        const int oct = 12 * static_cast<int>(stepCount_ % static_cast<uint32_t>(octaves_));
        for (int i = 0; i < nKeys_; ++i) {
            const int nt = keys_[i] + oct;
            if (nt > 127) continue;
            sink.arpNoteOn(nt, vel_[i]);
            sounding_[nSounding_++] = nt;
        }
    } else {
        int seq[kMaxKeys * 4];
        float vel[kMaxKeys * 4];
        const int at = position(buildSequence(seq, vel));
        if (seq[at] <= 127) {
            sink.arpNoteOn(seq[at], vel[at]);
            sounding_[nSounding_++] = seq[at];
        }
    }

    for (int i = 0; i < nPrev; ++i) {   // tied: end the previous step's notes unless they are sounding again
        bool again = false;
        for (int j = 0; j < nSounding_; ++j) again = again || (sounding_[j] == prev[i]);
        if (!again) sink.arpNoteOff(prev[i]);
    }

    ++stepCount_;
    gateOpen_ = !tie && nSounding_ > 0;
    toGateOff_ = toStep_ + stepSamples_ * static_cast<double>(gate_);
}

} // namespace tinyv
