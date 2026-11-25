// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV - engine implementation: note handling, voice allocation, modulation plumbing, FX chain and output stage.
#include "TinyVEngine.h"

namespace tinyv {

namespace {

inline float softLimit(float x)
{
    const float a = std::fabs(x);
    if (a <= 0.9f) return x;
    const float y = 0.9f + 0.1f * fastTanh((a - 0.9f) * 10.0f);
    return x < 0.0f ? -y : y;
}

constexpr int kOscStride = P_OSC2_WAVE - P_OSC1_WAVE;
constexpr int kLfoStride = P_LFO2_WAVE - P_LFO1_WAVE;
static_assert(kOscStride == 9 && P_OSC3_WAVE - P_OSC2_WAVE == kOscStride, "oscillator parameter blocks must be uniform");
static_assert(kLfoStride == 5, "LFO parameter blocks must be uniform");
static_assert(P_OSC2_LEVEL == P_OSC1_LEVEL + 1 && P_OSC3_LEVEL == P_OSC1_LEVEL + 2, "osc levels must be contiguous");

} // namespace

TinyVEngine::TinyVEngine(float sampleRate)
{
    for (int i = 0; i < P_COUNT; ++i) plain_[i] = kParams[i].def;
    std::memset(name_, 0, sizeof name_);
    std::memcpy(name_, "Init", 4);
    voiceMode_ = static_cast<int>(plain_[P_VOICE_MODE]);
    unison_ = static_cast<int>(plain_[P_UNISON]);
    arpOn_ = plain_[P_ARP_ON] > 0.5f;
    std::memset(mixL_, 0, sizeof mixL_);
    std::memset(mixR_, 0, sizeof mixR_);
    setSampleRate(sampleRate);
}

void TinyVEngine::setSampleRate(float sampleRate)
{
    sr_ = sampleRate > 1000.0f ? sampleRate : 44100.0f;
    volumeCoef_ = onePoleCoef(0.02f, sr_);
    reset();
    dirty_ = true;
    updateDerived();
}

void TinyVEngine::reset()
{
    for (int v = 0; v < MAX_VOICES; ++v) voices_[v].init(v, 0x7153u);
    arp_.reset();
    dist_.reset();
    eq_.reset();
    mod_.reset();
    delay_.reset();
    reverb_.reset();
    pan_.reset();
    std::memset(keyHeld_, 0, sizeof keyHeld_);
    std::memset(sustainedKey_, 0, sizeof sustainedKey_);
    pedal_ = false;
    monoCount_ = 0;
    lastPitch_ = -1.0f;
    bend_ = bendTarget_ = wheel_ = wheelTarget_ = 0.0f;
    freeLfoPhase_[0] = freeLfoPhase_[1] = 0.0f;
    ctrlLeft_ = kCtrl;
    volume_ = volumeTarget_;
}

// ---- parameters ------------------------------------------------------------------------------------------------------
void TinyVEngine::setParameter(int id, float norm)
{
    if (id < 0 || id >= P_COUNT) return;
    applyParam(id, fromNormalized(id, norm));
}

float TinyVEngine::getParameter(int id) const
{
    return (id >= 0 && id < P_COUNT) ? toNormalized(id, plain_[id]) : 0.0f;
}

void TinyVEngine::setParameterValue(int id, float plain)
{
    if (id < 0 || id >= P_COUNT) return;
    applyParam(id, plain);
}

float TinyVEngine::getParameterValue(int id) const
{
    return (id >= 0 && id < P_COUNT) ? plain_[id] : 0.0f;
}

void TinyVEngine::applyParam(int id, float plain)
{
    plain = clampPlain(id, plain);
    if (plain_[id] == plain) return;
    plain_[id] = plain;
    dirty_ = true;

    switch (id) {
    case P_ARP_ON: {
        const bool on = plain > 0.5f;
        if (on == arpOn_) break;
        if (arpOn_) arp_.stop(*this);
        releaseAllVoices();
        monoCount_ = 0;
        arpOn_ = on;
        arp_.reset();
        updateDerived();
        for (int n = 0; n < 128; ++n) {   // keys still held move to the new destination
            if (!keyHeld_[n]) continue;
            if (on) arp_.keyDown(n, 0.8f);
            else playOn(n, 0.8f);
        }
        break;
    }
    case P_VOICE_MODE:
        voiceMode_ = static_cast<int>(plain);
        releaseAllVoices();
        monoCount_ = 0;
        break;
    case P_UNISON:
        unison_ = static_cast<int>(plain);
        releaseAllVoices();
        monoCount_ = 0;
        break;
    default: break;
    }
}

float TinyVEngine::stepSamples(int div) const
{
    const float bpm = clampv(plain_[P_TEMPO], 20.0f, 300.0f);
    return kSyncDivBeats[clampv(div, 0, kNumSyncDivs - 1)] * 60.0f / bpm * sr_;
}

void TinyVEngine::updateDerived()
{
    dirty_ = false;
    const float* p = plain_;
    const float bpm = clampv(p[P_TEMPO], 20.0f, 300.0f);
    VoiceParams& v = vp_;
    v.sampleRate = sr_;

    for (int k = 0; k < 3; ++k) {
        const int b = P_OSC1_WAVE + k * kOscStride;
        VoiceParams::Osc& o = v.osc[k];
        o.wave = static_cast<int>(p[b + 0]);
        o.pitch = p[b + 1] * 12.0f + p[b + 2] + p[b + 3] * 0.01f;
        o.pw = p[b + 4];
        o.pwmLfo = p[b + 5] * 0.5f;                       // +-0.5 duty at full LFO
        o.pwmEnv = p[b + 6];                              // +-1 duty at full env (the pulse width wraps around)
        o.lfoPitch = modDepthCurve(p[b + 7]) * 60.0f;     // peak semitones per unit LFO1
        o.envPitch = modDepthCurve(p[b + 8]) * 120.0f;
        o.level = p[P_OSC1_LEVEL + k];
    }
    v.sync = p[P_SYNC] > 0.5f;
    v.fmAmount = p[P_FM_AMOUNT];
    v.fmEnv = p[P_FM_ENV];
    v.fmVel = p[P_FM_VEL];
    v.envFm.compute(p[P_FM_ATTACK], p[P_FM_DECAY], 0.0f, p[P_FM_DECAY], sr_);   // attack, then decay to zero
    v.noiseLevel = p[P_NOISE_LEVEL] * 0.94f;          // mixer balance black-box matched to a K-Station
    v.noiseType = static_cast<int>(p[P_NOISE_TYPE]);
    v.ringLevel = p[P_RING_LEVEL] * 0.79f;

    const float d = p[P_DRIVE];
    v.driveOn = d > 0.001f;
    v.driveGain = 1.0f + d * d * 12.0f;
    v.driveComp = 1.0f / (1.0f + (v.driveGain - 1.0f) * 0.3f);
    v.filterType = static_cast<int>(p[P_FILTER_TYPE]);
    v.filterSlope = static_cast<int>(p[P_FILTER_SLOPE]);
    v.cutoffNote = 16.0f + p[P_CUTOFF] * 119.0f;            // ~20 Hz .. ~20 kHz
    v.resonance = p[P_RESONANCE];
    v.keyTrack = p[P_KEY_TRACK];
    v.filterVelSemis = p[P_FILTER_VEL] * 36.0f;
    v.filterEnvSemis = modDepthCurve(p[P_FILTER_ENV]) * 120.0f;
    v.filterLfoSemis = modDepthCurve(p[P_FILTER_LFO]) * 60.0f;

    v.env1.compute(p[P_ENV1_ATTACK], p[P_ENV1_DECAY], p[P_ENV1_SUSTAIN], p[P_ENV1_RELEASE], sr_);
    v.env2.compute(p[P_ENV2_ATTACK], p[P_ENV2_DECAY], p[P_ENV2_SUSTAIN], p[P_ENV2_RELEASE], sr_);
    v.env1Vel = p[P_ENV1_VEL];
    v.env2Vel = p[P_ENV2_VEL];

    for (int i = 0; i < 2; ++i) {
        const int b = P_LFO1_WAVE + i * kLfoStride;
        v.lfoWave[i] = static_cast<int>(p[b + 0]);
        const int sync = static_cast<int>(p[b + 2]);
        const float hz = sync > 0 ? bpm / 60.0f / kSyncDivBeats[sync - 1] : lfoRateHz(p[b + 1]);
        v.lfoInc[i] = hz * kCtrl / sr_;
        v.lfoKeysync[i] = p[b + 3] > 0.5f;
        const float delaySec = p[b + 4] * p[b + 4] * 10.0f;
        v.lfoDelayInc[i] = delaySec < 0.001f ? 1.0f : kCtrl / (delaySec * sr_);
    }

    const float glideSec = p[P_GLIDE] * p[P_GLIDE] * 3.0f;
    v.glideLinear = p[P_GLIDE_MODE] > 0.5f;
    v.glideTicks = glideSec < 0.001f ? 0.0f : glideSec * sr_ / kCtrl;
    v.glideCoef = glideSec < 0.001f ? 1.0f : 1.0f - std::exp(-static_cast<float>(kCtrl) / (glideSec / 3.0f * sr_));

    v.driftCents = p[P_DRIFT] * 10.0f;
    v.randDetuneSemis = p[P_RAND_DETUNE] * 0.14f;   // up to +-14 cents (K-Station random detune at 127)
    // Reset options are named like the K-Station's (0 .. 336 "degrees"); black-box measured, they start the cycle
    // 7 + 0.4676 x label degrees in (so the options span about half a cycle).
    const int resetIdx = static_cast<int>(p[P_OSC_RESET] + 0.5f);
    v.oscReset = resetIdx >= 1;
    v.oscPhase = resetIdx >= 1 ? (7.0f + 0.4676f * 24.0f * static_cast<float>(resetIdx - 1)) / 360.0f : 0.0f;
    // Per-voice gain by unison count (black-box measured on a K-Station: stacking voices gets 2-3.4 dB louder overall).
    static constexpr float kUnisonGain[8] = { 1.0f, 0.911f, 0.829f, 0.737f, 0.644f, 0.562f, 0.502f, 0.455f };
    v.voiceGain = 0.4f * kUnisonGain[clampv(unisonCount(), 1, 8) - 1];

    // FX
    dist_.set(p[P_DIST_AMOUNT], static_cast<int>(p[P_DIST_TYPE]), p[P_DIST_TONE], sr_);
    eq_.set(p[P_EQ_LOW], p[P_EQ_HIGH], sr_);
    mod_.set(static_cast<int>(p[P_MOD_MODE]), p[P_MOD_RATE], p[P_MOD_DEPTH], p[P_MOD_FEEDBACK], p[P_MOD_MIX], sr_);
    const int dsync = static_cast<int>(p[P_DELAY_SYNC]);
    const float dsec = dsync > 0 ? kSyncDivBeats[dsync - 1] * 60.0f / bpm : 0.005f + p[P_DELAY_TIME] * p[P_DELAY_TIME] * 1.995f;
    delay_.set(p[P_DELAY_MIX], dsec, p[P_DELAY_FEEDBACK], p[P_DELAY_PINGPONG] > 0.5f, p[P_DELAY_DAMP],
               static_cast<int>(p[P_DELAY_RATIO] + 0.5f), p[P_DELAY_WIDTH], sr_);
    reverb_.set(p[P_REVERB_MIX], p[P_REVERB_SIZE], p[P_REVERB_DAMP], sr_);
    const int psync = static_cast<int>(p[P_AUTOPAN_SYNC]);
    const float phz = psync > 0 ? bpm / 60.0f / kSyncDivBeats[psync - 1] : 0.05f * std::pow(200.0f, p[P_AUTOPAN_RATE]);
    pan_.set(p[P_PAN], p[P_AUTOPAN_DEPTH], phz, sr_);

    volumeTarget_ = p[P_VOLUME] * p[P_VOLUME];
    arp_.setParams(static_cast<int>(p[P_ARP_MODE]), static_cast<int>(p[P_ARP_OCTAVES]),
                   stepSamples(static_cast<int>(p[P_ARP_RATE])), p[P_ARP_GATE]);
}

// ---- notes -----------------------------------------------------------------------------------------------------------
void TinyVEngine::noteOn(int note, float velocity)
{
    if (note < 0 || note > 127) return;
    if (!(velocity > 0.0f)) { noteOff(note); return; }
    keyHeld_[note] = true;
    sustainedKey_[note] = false;
    if (arpOn_) arp_.keyDown(note, clampv(velocity, 0.0f, 1.0f));
    else playOn(note, clampv(velocity, 0.0f, 1.0f));
}

void TinyVEngine::noteOff(int note)
{
    if (note < 0 || note > 127) return;
    keyHeld_[note] = false;
    if (pedal_) { sustainedKey_[note] = true; return; }
    keyRelease(note);
}

void TinyVEngine::keyRelease(int note)
{
    if (arpOn_) arp_.keyUp(note, *this);
    else playOff(note);
}

void TinyVEngine::controlChange(int cc, float value)
{
    value = clampv(value, 0.0f, 1.0f);
    switch (cc) {
    case 1: wheelTarget_ = value; break;
    case 64: {
        const bool down = value >= 0.5f;
        if (pedal_ && !down) {
            pedal_ = false;
            for (int n = 0; n < 128; ++n)
                if (sustainedKey_[n]) { sustainedKey_[n] = false; keyRelease(n); }
        }
        pedal_ = down;
        break;
    }
    case 120:   // all sound off
        for (Voice& v : voices_) v.kill();
        arp_.reset();
        monoCount_ = 0;
        break;
    case 121:   // reset controllers
        bendTarget_ = wheelTarget_ = 0.0f;
        controlChange(64, 0.0f);
        break;
    case 123: allNotesOff(); break;
    default: break;
    }
}

void TinyVEngine::pitchBend(float value) { bendTarget_ = clampv(value, -1.0f, 1.0f); }

void TinyVEngine::allNotesOff()
{
    arp_.stop(*this);
    releaseAllVoices();
    monoCount_ = 0;
    std::memset(keyHeld_, 0, sizeof keyHeld_);
    std::memset(sustainedKey_, 0, sizeof sustainedKey_);
}

void TinyVEngine::releaseAllVoices()
{
    for (Voice& v : voices_)
        if (v.gate) v.release();
}

int TinyVEngine::unisonCount() const { return clampv(unison_, 1, MAX_VOICES); }

void TinyVEngine::unisonSlot(int i, int u, float& detune, float& pan) const
{
    if (u <= 1) { detune = 0.0f; pan = 0.0f; return; }
    const float off = 2.0f * static_cast<float>(i) / static_cast<float>(u - 1) - 1.0f;   // -1 .. +1
    const float d = plain_[P_UNI_DETUNE];
    detune = off * d * std::sqrt(d) * 0.6f;                                               // up to +-0.6 semitone
    pan = off * plain_[P_UNI_SPREAD];
}

int TinyVEngine::pickVoice(const bool* taken) const
{
    int best = -1;
    for (int v = 0; v < MAX_VOICES; ++v)                  // 1. idle
        if (!taken[v] && !voices_[v].active()) return v;
    float bestLevel = 2.0f;
    for (int v = 0; v < MAX_VOICES; ++v)                  // 2. quietest releasing voice
        if (!taken[v] && !voices_[v].gate && voices_[v].level() < bestLevel) { bestLevel = voices_[v].level(); best = v; }
    if (best >= 0) return best;
    uint32_t oldest = 0xFFFFFFFFu;
    for (int v = 0; v < MAX_VOICES; ++v)                  // 3. oldest held voice
        if (!taken[v] && voices_[v].age <= oldest) { oldest = voices_[v].age; best = v; }
    return best < 0 ? 0 : best;
}

void TinyVEngine::playOn(int note, float velocity)
{
    if (note < 0 || note > 127) return;
    if (dirty_) updateDerived();
    const int u = unisonCount();
    const bool glideOn = plain_[P_GLIDE] > 0.001f;
    const bool autoGlide = plain_[P_GLIDE_AUTO] > 0.5f;

    if (voiceMode_ == VM_POLY) {
        bool anyGate = false;
        for (const Voice& v : voices_) anyGate = anyGate || v.gate;
        const float from = (glideOn && lastPitch_ >= 0.0f && (!autoGlide || anyGate)) ? lastPitch_ : -1.0f;
        bool taken[MAX_VOICES] = {};
        int chosen[MAX_VOICES];
        int nc = 0;
        for (int v = 0; v < MAX_VOICES && nc < u; ++v)    // a repeated note reuses its own voices
            if (voices_[v].note == note && voices_[v].active()) { taken[v] = true; chosen[nc++] = v; }
        while (nc < u) {
            const int v = pickVoice(taken);
            taken[v] = true;
            chosen[nc++] = v;
        }
        for (int i = 0; i < u; ++i) {
            float det, pan;
            unisonSlot(i, u, det, pan);
            Voice& v = voices_[chosen[i]];
            v.start(note, velocity, det, pan, from, vp_, freeLfoPhase_, i);
            v.age = ++ageCounter_;
        }
    } else {
        const bool wasHeld = monoCount_ > 0;
        for (int i = 0; i < monoCount_; ++i) {             // move the note to the top of the stack
            if (monoStack_[i] != note) continue;
            for (int j = i + 1; j < monoCount_; ++j) { monoStack_[j - 1] = monoStack_[j]; monoVel_[j - 1] = monoVel_[j]; }
            --monoCount_;
            break;
        }
        if (monoCount_ == 16) {
            for (int j = 1; j < 16; ++j) { monoStack_[j - 1] = monoStack_[j]; monoVel_[j - 1] = monoVel_[j]; }
            --monoCount_;
        }
        monoStack_[monoCount_] = note;
        monoVel_[monoCount_] = velocity;
        ++monoCount_;

        if (!wasHeld || !voices_[0].active()) {
            const float from = (glideOn && lastPitch_ >= 0.0f && !autoGlide) ? lastPitch_ : -1.0f;
            for (int i = 0; i < u; ++i) {
                float det, pan;
                unisonSlot(i, u, det, pan);
                voices_[i].start(note, velocity, det, pan, from, vp_, freeLfoPhase_, i);
                voices_[i].age = ++ageCounter_;
            }
            for (int i = u; i < MAX_VOICES; ++i)
                if (voices_[i].gate) voices_[i].release();
        } else {
            const bool r1 = voiceMode_ == VM_MONO && plain_[P_ENV1_TRIGGER] > 0.5f;
            const bool r2 = voiceMode_ == VM_MONO && plain_[P_ENV2_TRIGGER] > 0.5f;
            for (int i = 0; i < u; ++i) voices_[i].legato(note, velocity, glideOn, r1, r2, vp_);
        }
    }
    lastPitch_ = static_cast<float>(note);
}

void TinyVEngine::playOff(int note)
{
    if (voiceMode_ == VM_POLY) {
        for (Voice& v : voices_)
            if (v.gate && v.note == note) v.release();
        return;
    }
    int idx = -1;
    for (int i = 0; i < monoCount_; ++i)
        if (monoStack_[i] == note) { idx = i; break; }
    if (idx < 0) return;
    const bool wasTop = idx == monoCount_ - 1;
    for (int j = idx + 1; j < monoCount_; ++j) { monoStack_[j - 1] = monoStack_[j]; monoVel_[j - 1] = monoVel_[j]; }
    --monoCount_;
    if (monoCount_ == 0) {
        releaseAllVoices();
    } else if (wasTop) {   // fall back to the most recent key still held
        const int nt = monoStack_[monoCount_ - 1];
        const float vel = monoVel_[monoCount_ - 1];
        const bool r1 = voiceMode_ == VM_MONO && plain_[P_ENV1_TRIGGER] > 0.5f;
        const bool r2 = voiceMode_ == VM_MONO && plain_[P_ENV2_TRIGGER] > 0.5f;
        const bool glideOn = plain_[P_GLIDE] > 0.001f;
        const int u = unisonCount();
        for (int i = 0; i < u; ++i) voices_[i].legato(nt, vel, glideOn, r1, r2, vp_);
        lastPitch_ = static_cast<float>(nt);
    }
}

// ---- audio -----------------------------------------------------------------------------------------------------------
void TinyVEngine::controlTick()
{
    bend_ += (bendTarget_ - bend_) * 0.25f;
    wheel_ += (wheelTarget_ - wheel_) * 0.1f;
    bend_ = flushTiny(bend_);
    wheel_ = flushTiny(wheel_);
    vp_.pitchMod = bend_ * plain_[P_BEND_RANGE];
    vp_.vibSemis = wheel_ * plain_[P_WHEEL_VIB];
    vp_.wheelCutoffSemis = wheel_ * plain_[P_WHEEL_CUTOFF] * 48.0f;
    for (int i = 0; i < 2; ++i) {
        freeLfoPhase_[i] += vp_.lfoInc[i];
        if (freeLfoPhase_[i] >= 1.0f) freeLfoPhase_[i] -= std::floor(freeLfoPhase_[i]);
    }
    for (Voice& v : voices_)
        if (v.active()) v.control(vp_);
}

void TinyVEngine::renderChunk(float* L, float* R, int n)
{
    for (Voice& v : voices_)
        if (v.active()) v.render(vp_, L, R, n);
}

void TinyVEngine::processBlock(float* outL, float* outR, int numFrames)
{
    if (!outL || !outR || numFrames <= 0) return;
    ScopedFlushDenormals ftz;
    if (dirty_) updateDerived();

    int done = 0;
    while (done < numFrames) {
        const int n = (numFrames - done) < kMaxBlock ? (numFrames - done) : kMaxBlock;
        std::memset(mixL_, 0, sizeof(float) * static_cast<size_t>(n));
        std::memset(mixR_, 0, sizeof(float) * static_cast<size_t>(n));

        int pos = 0;
        while (pos < n) {
            if (arpOn_) arp_.fireDue(*this);
            if (ctrlLeft_ == kCtrl) controlTick();
            int chunk = (n - pos) < ctrlLeft_ ? (n - pos) : ctrlLeft_;
            if (arpOn_ && arp_.running()) {
                const int next = arp_.samplesToNextEvent();
                if (next > 0 && next < chunk) chunk = next;
            }
            renderChunk(mixL_ + pos, mixR_ + pos, chunk);
            if (arpOn_) arp_.advance(chunk, *this);
            pos += chunk;
            ctrlLeft_ -= chunk;
            if (ctrlLeft_ <= 0) ctrlLeft_ = kCtrl;
        }

        dist_.process(mixL_, mixR_, n);
        eq_.process(mixL_, mixR_, n);
        mod_.process(mixL_, mixR_, n);
        delay_.process(mixL_, mixR_, n);
        reverb_.process(mixL_, mixR_, n);
        pan_.process(mixL_, mixR_, n);

        for (int i = 0; i < n; ++i) {
            volume_ += (volumeTarget_ - volume_) * volumeCoef_;
            outL[done + i] = softLimit(mixL_[i] * volume_);
            outR[done + i] = softLimit(mixR_[i] * volume_);
        }
        done += n;
    }
}

// ---- patches / status ------------------------------------------------------------------------------------------------
void TinyVEngine::loadPatch(const TinyVPatch& patch)
{
    for (int i = 0; i < P_COUNT; ++i)
        if (!(kParams[i].flags & PF_NOT_IN_PATCH)) applyParam(i, patch.values[i]);
    setPatchName(patch.name);
    if (dirty_) updateDerived();
}

void TinyVEngine::storePatch(TinyVPatch& patch) const
{
    for (int i = 0; i < P_COUNT; ++i) patch.values[i] = plain_[i];
    std::memcpy(patch.name, name_, sizeof patch.name);
}

void TinyVEngine::setPatchName(const char* name)
{
    TinyVPatch tmp;
    tmp.setName(name);
    std::memcpy(name_, tmp.name, sizeof name_);
}

uint8_t TinyVEngine::activeVoiceMask() const
{
    uint8_t m = 0;
    for (int v = 0; v < MAX_VOICES; ++v)
        if (voices_[v].active()) m = static_cast<uint8_t>(m | (1u << v));
    return m;
}

int TinyVEngine::activeVoiceCount() const
{
    int c = 0;
    for (const Voice& v : voices_) c += v.active() ? 1 : 0;
    return c;
}

int TinyVEngine::debugCountDenormals() const
{
    int c = 0;
    for (const Voice& v : voices_) c += v.debugCountDenormals();
    c += dist_.debugCountDenormals() + eq_.debugCountDenormals() + mod_.debugCountDenormals();
    c += delay_.debugCountDenormals() + reverb_.debugCountDenormals();
    c += isDenormal(bend_) + isDenormal(wheel_) + isDenormal(volume_);
    return c;
}

} // namespace tinyv
