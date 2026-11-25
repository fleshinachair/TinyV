// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV - arpeggiator implementation. Fixed-size arrays only.
#include "Arpeggiator.h"

namespace tinyv {

void Arpeggiator::reset()
{
    nKeys_ = nSounding_ = 0;
    running_ = gateOpen_ = false;
    index_ = -1;
    dir_ = 1;
    stepCount_ = 0;
    toStep_ = toGateOff_ = 0.0;
    rng_.seed(0x51A7E5u);
}

void Arpeggiator::setParams(int mode, int octaves, double stepSamples, float gate)
{
    mode_ = clampv(mode, 0, 5);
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
    lastVel_ = velocity;
    if (!running_) {             // first key: start on this sample, from the top of the pattern
        running_ = true;
        toStep_ = 0.0;
        index_ = -1;
        dir_ = 1;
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

int Arpeggiator::buildSequence(int* out) const
{
    int base[kMaxKeys];
    const int n = nKeys_;
    for (int i = 0; i < n; ++i) base[i] = keys_[i];
    if (mode_ != AM_PLAYED) {   // ascending pitch order (insertion sort, n <= 16)
        for (int i = 1; i < n; ++i) {
            const int v = base[i];
            int j = i - 1;
            while (j >= 0 && base[j] > v) { base[j + 1] = base[j]; --j; }
            base[j + 1] = v;
        }
    }
    int len = 0;
    for (int o = 0; o < octaves_; ++o)
        for (int i = 0; i < n; ++i) out[len++] = base[i] + 12 * o;
    return len;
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

    int seq[kMaxKeys * 4];
    const int len = buildSequence(seq);
    const float vel = lastVel_;

    if (mode_ == AM_CHORD) {
        const int oct = 12 * (stepCount_ % octaves_);
        for (int i = 0; i < nKeys_; ++i) {
            const int nt = keys_[i] + oct;
            if (nt > 127) continue;
            sink.arpNoteOn(nt, vel_[i]);
            sounding_[nSounding_++] = nt;
        }
    } else {
        switch (mode_) {
        case AM_DOWN: index_ = index_ <= 0 ? len - 1 : index_ - 1; break;
        case AM_UPDOWN:
            if (len == 1) { index_ = 0; break; }
            index_ += dir_;
            if (index_ >= len) { index_ = len - 2; dir_ = -1; }
            else if (index_ < 0) { index_ = 1; dir_ = 1; }
            break;
        case AM_RANDOM: index_ = static_cast<int>(rng_.next() % static_cast<uint32_t>(len)); break;
        default: index_ = (index_ + 1) % len; break;   // Up, Played
        }
        index_ = clampv(index_, 0, len - 1);
        const int nt = seq[index_];
        if (nt <= 127) {
            sink.arpNoteOn(nt, vel);
            sounding_[nSounding_++] = nt;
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
