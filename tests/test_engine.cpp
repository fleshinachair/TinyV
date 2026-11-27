// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV - host-side engine test: renders a WAV demo (chords, supersaw unison, acid mono line, arp, self-oscillating
// filter, sync/FM lead, FX tails) and verifies:
//   * zero heap allocations inside processBlock / note / parameter / patch calls (global operator new is counted)
//   * zero denormals in the output and anywhere in the DSP state, including a long silent FX tail
//   * no NaN/Inf, output inside [-1, 1]
//   * band-limiting (BLEP saw aliasing vs naive), filter self-oscillation, voice allocation, mono/legato, unison, arp
//   * CPU: real-time factor of a worst-case 8-voice patch with every FX on
//
// Usage: test_engine [out.wav]     (default build/tinyv_demo.wav)
#include "TestUtil.h"

#include <chrono>
#include <cmath>
#include <cstdint>

#include "../dsp/Arpeggiator.h"
#include "../dsp/Oscillator.h"
#include "../dsp/TinyVEngine.h"

using namespace tinyv;

namespace {

constexpr float kSr = 44100.0f;
constexpr int kBlock = 128;

struct Stats {
    long frames = 0;
    long badSamples = 0;     // NaN / Inf / out of range
    long denormalSamples = 0;
    float peak = 0.0f;
    double seconds = 0.0;    // wall time spent in processBlock
};

// Fixed-size stereo WAV accumulator (static storage, so the test itself does not allocate during rendering).
constexpr long kMaxWavFrames = static_cast<long>(kSr) * 60;
static int16_t g_wav[kMaxWavFrames * 2];
static long g_wavFrames = 0;

void appendWav(const float* L, const float* R, int n)
{
    for (int i = 0; i < n && g_wavFrames < kMaxWavFrames; ++i, ++g_wavFrames) {
        g_wav[g_wavFrames * 2] = static_cast<int16_t>(std::lrint(clampv(L[i], -1.0f, 1.0f) * 32767.0f));
        g_wav[g_wavFrames * 2 + 1] = static_cast<int16_t>(std::lrint(clampv(R[i], -1.0f, 1.0f) * 32767.0f));
    }
}

bool writeWav(const char* path)
{
    FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    const uint32_t dataBytes = static_cast<uint32_t>(g_wavFrames) * 4u;
    auto u32 = [&](uint32_t v) { unsigned char b[4] = { (unsigned char)v, (unsigned char)(v >> 8), (unsigned char)(v >> 16), (unsigned char)(v >> 24) }; std::fwrite(b, 1, 4, f); };
    auto u16 = [&](uint16_t v) { unsigned char b[2] = { (unsigned char)v, (unsigned char)(v >> 8) }; std::fwrite(b, 1, 2, f); };
    std::fwrite("RIFF", 1, 4, f); u32(36 + dataBytes); std::fwrite("WAVE", 1, 4, f);
    std::fwrite("fmt ", 1, 4, f); u32(16); u16(1); u16(2); u32(static_cast<uint32_t>(kSr)); u32(static_cast<uint32_t>(kSr) * 4); u16(4); u16(16);
    std::fwrite("data", 1, 4, f); u32(dataBytes);
    for (long i = 0; i < g_wavFrames * 2; ++i) u16(static_cast<uint16_t>(g_wav[i]));
    std::fclose(f);
    return true;
}

// Event callback signature: called before each block with the block's start time in seconds.
template <typename F>
void render(TinyVEngine& e, float seconds, Stats& st, F&& onBlock, bool toWav = true)
{
    static float L[kBlock], R[kBlock];
    const long blocks = static_cast<long>(seconds * kSr / kBlock);
    for (long b = 0; b < blocks; ++b) {
        onBlock(static_cast<float>(b) * kBlock / kSr, b);
        const auto t0 = std::chrono::steady_clock::now();
        e.processBlock(L, R, kBlock);
        const auto t1 = std::chrono::steady_clock::now();
        st.seconds += std::chrono::duration<double>(t1 - t0).count();
        for (int i = 0; i < kBlock; ++i) {
            for (float x : { L[i], R[i] }) {
                if (!std::isfinite(x) || std::fabs(x) > 1.0f) ++st.badSamples;
                if (isDenormal(x)) ++st.denormalSamples;
                if (std::fabs(x) > st.peak) st.peak = std::fabs(x);
            }
        }
        st.frames += kBlock;
        if (toWav) appendWav(L, R, kBlock);
    }
}

void initPatch(TinyVEngine& e)
{
    TinyVPatch p;
    p.setDefaults();
    e.loadPatch(p);
}

inline void sp(TinyVEngine& e, int id, float v) { e.setParameterValue(id, v); }

// ---- unit checks -------------------------------------------------------------------------------------------------------
void testParams()
{
    std::printf("== parameter table\n");
    for (int i = 0; i < P_COUNT; ++i) {
        const ParamInfo& p = kParams[i];
        CHECKF(p.def >= p.min && p.def <= p.max, "%s default out of range", p.key);
        CHECKF(std::strlen(p.label) <= 8, "%s label too long", p.key);
        CHECKF(findParam(p.key) == i, "%s key not unique", p.key);
        if (p.type == ParamType::Enum || p.type == ParamType::Bool)
            CHECKF(enumOptionCount(i) == static_cast<int>(p.max - p.min) + 1, "%s option count", p.key);
        for (float t : { 0.0f, 0.25f, 0.5f, 0.77f, 1.0f }) {
            const float plain = fromNormalized(i, t);
            const float back = fromNormalized(i, toNormalized(i, plain));
            CHECKF(std::fabs(back - plain) < 1e-4f * (1.0f + std::fabs(p.max - p.min)), "%s round trip %f", p.key, (double)t);
        }
    }
}

double inharmonicDb(bool blep, float f0)
{
    const int N = static_cast<int>(kSr);   // 1 Hz bins; f0 integer -> harmonics exactly on bins
    static float x[44100];
    BlepOscillator osc;
    osc.setWave(OW_SAW);
    osc.reset(0.0f);
    const float dt = f0 / kSr;
    float ph = 0.0f;
    for (int i = 0; i < N; ++i) {
        if (blep) x[i] = osc.tick(dt);
        else { x[i] = 2.0f * ph - 1.0f; ph += dt; if (ph >= 1.0f) ph -= 1.0f; }
    }
    double total = 0.0;
    for (int i = 0; i < N; ++i) total += static_cast<double>(x[i]) * x[i];
    total *= N;
    double harm = 0.0;
    for (int h = 1; h * f0 < kSr * 0.5f; ++h) {
        for (int k = h * static_cast<int>(f0) - 1; k <= h * static_cast<int>(f0) + 1; ++k) {   // Goertzel at bin k
            const double w = 2.0 * 3.14159265358979 * k / N, c = 2.0 * std::cos(w);
            double s1 = 0, s2 = 0;
            for (int i = 0; i < N; ++i) { const double s0 = x[i] + c * s1 - s2; s2 = s1; s1 = s0; }
            harm += 2.0 * (s1 * s1 + s2 * s2 - c * s1 * s2);
        }
    }
    const double inh = std::fmax(total - harm, 1e-30);
    return 10.0 * std::log10(inh / total);
}

void testAliasing()
{
    std::printf("== band-limited saw (3520 Hz)\n");
    const double naive = inharmonicDb(false, 3520.0f), blep = inharmonicDb(true, 3520.0f);
    std::printf("   inharmonic (alias) energy: naive %.1f dB, polyBLEP %.1f dB\n", naive, blep);
    CHECKF(blep < naive - 10.0, "BLEP should beat naive by >10 dB (naive %.1f, blep %.1f)", naive, blep);
}

void testSelfOscillation(TinyVEngine& e)
{
    std::printf("== filter self-oscillation\n");
    initPatch(e);
    sp(e, P_OSC1_LEVEL, 0.0f);
    sp(e, P_NOISE_LEVEL, 1.0f);
    sp(e, P_RESONANCE, 1.0f);
    sp(e, P_CUTOFF, 0.55f);
    sp(e, P_FILTER_ENV, 0.0f);
    sp(e, P_ENV1_SUSTAIN, 1.0f);
    static float L[kBlock], R[kBlock];
    e.noteOn(60, 1.0f);
    for (int b = 0; b < 20; ++b) e.processBlock(L, R, kBlock);
    sp(e, P_NOISE_LEVEL, 0.0f);   // remove the excitation: a self-oscillating filter keeps ringing
    double rms = 0.0;
    float peak = 0.0f;
    for (int b = 0; b < 344; ++b) {
        e.processBlock(L, R, kBlock);
        if (b >= 300) for (int i = 0; i < kBlock; ++i) { rms += L[i] * L[i]; peak = std::fmax(peak, std::fabs(L[i])); }
    }
    rms = std::sqrt(rms / (44.0 * kBlock));
    std::printf("   1 s after the noise stops: rms %.4f peak %.3f\n", rms, (double)peak);
    CHECKF(rms > 0.01, "filter should sustain oscillation (rms %.5f)", rms);
    CHECK(peak <= 1.0f);
    e.allNotesOff();
    e.reset();
}

void testVoices(TinyVEngine& e)
{
    std::printf("== voice allocation / modes\n");
    static float L[kBlock], R[kBlock];
    initPatch(e);
    e.reset();
    for (int n = 0; n < 8; ++n) e.noteOn(48 + n, 0.8f);
    e.processBlock(L, R, kBlock);
    CHECK(e.activeVoiceCount() == 8);
    e.noteOn(70, 0.8f);   // 9th note steals
    e.processBlock(L, R, kBlock);
    CHECK(e.activeVoiceCount() == 8);
    e.allNotesOff();
    e.reset();

    sp(e, P_UNISON, 4);
    e.noteOn(60, 0.8f);
    e.noteOn(64, 0.8f);
    e.processBlock(L, R, kBlock);
    CHECKF(e.activeVoiceCount() == 8, "unison 4 x 2 notes = 8 voices, got %d", e.activeVoiceCount());
    e.allNotesOff();
    e.reset();

    sp(e, P_UNISON, 1);
    sp(e, P_VOICE_MODE, VM_LEGATO);
    e.noteOn(60, 0.8f);
    e.noteOn(64, 0.8f);
    e.noteOn(67, 0.8f);
    e.processBlock(L, R, kBlock);
    CHECKF(e.activeVoiceCount() == 1, "legato uses one voice, got %d", e.activeVoiceCount());
    e.noteOff(67);
    e.noteOff(64);
    e.processBlock(L, R, kBlock);
    CHECK(e.activeVoiceCount() == 1);   // still holding 60
    e.noteOff(60);
    for (int b = 0; b < 400; ++b) e.processBlock(L, R, kBlock);
    CHECKF(e.activeVoiceCount() == 0, "voice should finish its release, %d active", e.activeVoiceCount());

    // sustain pedal
    sp(e, P_VOICE_MODE, VM_POLY);
    e.controlChange(64, 1.0f);
    e.noteOn(60, 0.8f);
    e.noteOff(60);
    for (int b = 0; b < 100; ++b) e.processBlock(L, R, kBlock);
    CHECK(e.activeVoiceCount() == 1);
    e.controlChange(64, 0.0f);
    for (int b = 0; b < 400; ++b) e.processBlock(L, R, kBlock);
    CHECK(e.activeVoiceCount() == 0);
    e.reset();
}

struct ArpLog final : ArpSink {
    int onNote[64] = {}, onTime[64] = {}, offTime[64] = {};
    float onVel[64] = {};
    int nOn = 0, nOff = 0, now = 0;
    void arpNoteOn(int n, float v) override { if (nOn < 64) { onNote[nOn] = n; onVel[nOn] = v; onTime[nOn] = now; ++nOn; } }
    void arpNoteOff(int) override { if (nOff < 64) offTime[nOff++] = now; }
};

void runArp(Arpeggiator& a, ArpLog& log, int until)
{
    while (log.now < until) {
        a.fireDue(log);
        int step = a.samplesToNextEvent();
        if (step <= 0) step = 1;
        if (log.now + step > until) step = until - log.now;
        log.now += step;
        a.advance(step, log);
    }
}

// Behaviour measured on a K-Station: step order per mode, each key's own velocity, and a key added mid-run.
void testArpModes()
{
    const struct { int mode; int notes[10]; } cases[] = {
        { AM_UP,      { 60, 64, 67, 60, 64, 67, 60, 64, 67, 60 } },
        { AM_DOWN,    { 67, 64, 60, 67, 64, 60, 67, 64, 60, 67 } },
        { AM_UPDOWN,  { 60, 64, 67, 64, 60, 64, 67, 64, 60, 64 } },
        { AM_UPDOWN2, { 60, 64, 67, 67, 64, 60, 60, 64, 67, 67 } },
        { AM_PLAYED,  { 67, 60, 64, 67, 60, 64, 67, 60, 64, 67 } },
    };
    for (const auto& c : cases) {
        Arpeggiator a;
        ArpLog log;
        a.reset();
        a.setParams(c.mode, 1, 1000.0, 0.5f);
        a.keyDown(67, 0.3f);
        a.keyDown(60, 0.9f);
        a.keyDown(64, 0.6f);
        runArp(a, log, 9500);
        CHECK(log.nOn == 10);
        for (int i = 0; i < 10; ++i) {
            CHECKF(log.onNote[i] == c.notes[i], "mode %d step %d note %d", c.mode, i, log.onNote[i]);
            const float v = log.onNote[i] == 60 ? 0.9f : log.onNote[i] == 64 ? 0.6f : 0.3f;
            CHECKF(log.onVel[i] == v, "mode %d step %d velocity %f", c.mode, i, static_cast<double>(log.onVel[i]));
        }
    }
    Arpeggiator a;   // three keys, a fourth added after four steps: the step count carries on over the new list
    ArpLog log;
    a.reset();
    a.setParams(AM_UP, 1, 1000.0, 0.5f);
    for (int n : { 60, 64, 67 }) a.keyDown(n, 0.8f);
    runArp(a, log, 3500);
    a.keyDown(48, 0.8f);
    runArp(a, log, 7500);
    const int expect[8] = { 60, 64, 67, 60, 48, 60, 64, 67 };
    CHECK(log.nOn == 8);
    for (int i = 0; i < 8; ++i) CHECKF(log.onNote[i] == expect[i], "added key: step %d note %d", i, log.onNote[i]);
}

void testArp()
{
    std::printf("== arpeggiator timing\n");
    Arpeggiator a;
    ArpLog log;
    a.reset();
    a.setParams(AM_UP, 2, 1000.0, 0.5f);
    a.keyDown(64, 0.9f);
    a.keyDown(60, 0.9f);
    a.keyDown(67, 0.9f);
    while (log.now < 6000) {
        a.fireDue(log);
        int step = a.samplesToNextEvent();
        if (step <= 0) step = 1;
        if (log.now + step > 6000) step = 6000 - log.now;
        log.now += step;
        a.advance(step, log);
    }
    const int expect[6] = { 60, 64, 67, 72, 76, 79 };
    CHECK(log.nOn >= 6);
    for (int i = 0; i < 6 && i < log.nOn; ++i) {
        CHECKF(log.onNote[i] == expect[i], "step %d note %d", i, log.onNote[i]);
        CHECKF(log.onTime[i] == i * 1000, "step %d at %d", i, log.onTime[i]);
        CHECKF(log.offTime[i] == i * 1000 + 500, "gate %d off at %d", i, log.offTime[i]);
    }
}

} // namespace

int main(int argc, char** argv)
{
    const char* wavPath = argc > 1 ? argv[1] : "build/tinyv_demo.wav";
    std::printf("TinyV engine test (sizeof(TinyVEngine) = %u KB)\n", static_cast<unsigned>(sizeof(TinyVEngine) / 1024));

    testParams();
    testAliasing();
    testArp();
    testArpModes();

    TinyVEngine* engine = new TinyVEngine(kSr);   // the one allocation, outside the audio path
    TinyVEngine& e = *engine;
    testSelfOscillation(e);
    testVoices(e);

    std::printf("== demo render (%s)\n", wavPath);
    Stats st;
    long allocs = 0;
    {
        AllocWindow win;   // everything below that touches the engine must not allocate
        TinyVPatch patch;

        // 1. Init saw chord with the default filter envelope.
        initPatch(e);
        sp(e, P_REVERB_MIX, 0.2f);
        render(e, 3.0f, st, [&](float t, long b) {
            if (b == 0) { e.noteOn(48, 0.9f); e.noteOn(55, 0.8f); e.noteOn(58, 0.8f); e.noteOn(63, 0.8f); }
            if (t >= 2.0f && t < 2.0f + kBlock / kSr) for (int n : { 48, 55, 58, 63 }) e.noteOff(n);
        });

        // 2. Supersaw pad: 4-voice unison x 2 notes, chorus + reverb + slow auto-pan.
        e.storePatch(patch);
        patch.setName("Test Supersaw");
        patch.set(P_UNISON, 4); patch.set(P_UNI_DETUNE, 0.6f); patch.set(P_UNI_SPREAD, 1.0f);
        patch.set(P_OSC2_LEVEL, 0.6f); patch.set(P_OSC2_CENTS, 9.0f);
        patch.set(P_ENV1_ATTACK, 0.45f); patch.set(P_ENV1_RELEASE, 0.6f); patch.set(P_CUTOFF, 0.7f);
        patch.set(P_MOD_MODE, MM_CHORUS); patch.set(P_MOD_MIX, 0.5f);
        patch.set(P_REVERB_MIX, 0.35f); patch.set(P_REVERB_SIZE, 0.8f);
        patch.set(P_AUTOPAN_DEPTH, 0.4f); patch.set(P_AUTOPAN_RATE, 0.3f);
        e.loadPatch(patch);
        render(e, 4.0f, st, [&](float t, long b) {
            if (b == 0) { e.noteOn(57, 0.8f); e.noteOn(64, 0.8f); }
            if (t >= 3.0f && t < 3.0f + kBlock / kSr) { e.noteOff(57); e.noteOff(64); }
        });

        // 3. Acid mono legato line: 24 dB resonant LP, glide, accents.
        initPatch(e);
        sp(e, P_VOICE_MODE, VM_LEGATO); sp(e, P_GLIDE, 0.25f); sp(e, P_GLIDE_AUTO, 1.0f);
        sp(e, P_OSC1_WAVE, OW_SAW); sp(e, P_CUTOFF, 0.3f); sp(e, P_RESONANCE, 0.85f);
        sp(e, P_FILTER_ENV, 0.55f); sp(e, P_ENV2_DECAY, 0.35f); sp(e, P_ENV2_SUSTAIN, 0.0f);
        sp(e, P_DRIVE, 0.4f); sp(e, P_DELAY_MIX, 0.25f); sp(e, P_DELAY_SYNC, 9);   // 1/8D
        sp(e, P_TEMPO, 128.0f);
        {
            const int line[16] = { 36, 36, 48, 36, 39, 36, 46, 48, 36, 36, 51, 36, 43, 41, 39, 36 };
            const long stepBlocks = static_cast<long>(kSr * 60.0f / 128.0f / 4.0f / kBlock);
            render(e, 4.0f, st, [&](float, long b) {
                if (b % stepBlocks == 0) {
                    const long s = (b / stepBlocks) % 16;
                    const int prev = line[(s + 15) % 16];
                    e.noteOn(line[s], (s % 4 == 0) ? 1.0f : 0.6f);   // overlap first, then release: legato glide
                    if (prev != line[s]) e.noteOff(prev);
                }
            });
            for (int n : line) e.noteOff(n);
        }

        // 4. Arpeggiator: Up/Down, 2 octaves, 1/16 at 128 bpm, ping-pong delay, sustain pedal held.
        initPatch(e);
        sp(e, P_TEMPO, 128.0f);
        sp(e, P_ARP_ON, 1.0f); sp(e, P_ARP_MODE, AM_UPDOWN); sp(e, P_ARP_OCTAVES, 2); sp(e, P_ARP_RATE, 3);
        sp(e, P_ARP_GATE, 0.4f); sp(e, P_OSC1_WAVE, OW_PULSE); sp(e, P_OSC1_PW, 0.3f); sp(e, P_OSC1_PWM_LFO, 0.3f);
        sp(e, P_ENV1_DECAY, 0.3f); sp(e, P_ENV1_SUSTAIN, 0.2f); sp(e, P_FILTER_ENV, 0.45f);
        sp(e, P_DELAY_MIX, 0.35f); sp(e, P_DELAY_SYNC, 7); sp(e, P_DELAY_PINGPONG, 1.0f);
        render(e, 4.0f, st, [&](float t, long b) {
            if (b == 0) { e.noteOn(60, 0.9f); e.noteOn(63, 0.9f); e.noteOn(67, 0.9f); }
            if (t >= 2.0f && t < 2.0f + kBlock / kSr) e.noteOn(70, 0.9f);
            if (t >= 3.5f && t < 3.5f + kBlock / kSr) for (int n : { 60, 63, 67, 70 }) e.noteOff(n);
        });
        sp(e, P_ARP_ON, 0.0f);

        // 5. Self-oscillating filter swept by host automation.
        initPatch(e);
        sp(e, P_OSC1_LEVEL, 0.0f); sp(e, P_NOISE_LEVEL, 0.05f); sp(e, P_RESONANCE, 1.0f);
        sp(e, P_FILTER_ENV, 0.0f); sp(e, P_ENV1_SUSTAIN, 1.0f); sp(e, P_KEY_TRACK, 0.0f);
        render(e, 3.0f, st, [&](float t, long b) {
            if (b == 0) e.noteOn(60, 1.0f);
            e.setParameter(P_CUTOFF, 0.3f + 0.4f * (0.5f - 0.5f * std::cos(t * 2.0f)));
            if (t >= 2.5f && t < 2.5f + kBlock / kSr) e.noteOff(60);
        });

        // 6. Sync + FM + ring lead with drive, distortion, phaser, EQ, bends and mod wheel.
        initPatch(e);
        sp(e, P_VOICE_MODE, VM_MONO); sp(e, P_SYNC, 1.0f); sp(e, P_OSC2_LEVEL, 0.8f); sp(e, P_OSC1_LEVEL, 0.2f);
        sp(e, P_OSC2_ENV_PITCH, 0.6f); sp(e, P_OSC3_LEVEL, 0.3f); sp(e, P_FM_AMOUNT, 0.4f); sp(e, P_RING_LEVEL, 0.2f);
        sp(e, P_DIST_AMOUNT, 0.5f); sp(e, P_EQ_LOW, 4.0f); sp(e, P_EQ_HIGH, -3.0f);
        sp(e, P_MOD_MODE, MM_PHASER); sp(e, P_MOD_FEEDBACK, 0.6f); sp(e, P_REVERB_MIX, 0.3f);
        render(e, 4.0f, st, [&](float t, long b) {
            if (b == 0) e.noteOn(62, 0.9f);
            e.pitchBend(t > 1.0f && t < 2.0f ? std::sin((t - 1.0f) * 3.14159f) : 0.0f);
            e.controlChange(1, t > 2.0f ? 1.0f : 0.0f);
            if (t >= 3.0f && t < 3.0f + kBlock / kSr) e.noteOff(62);
        });

        // 7. Silent tail: long reverb + delay feedback decay into the denormal range.
        sp(e, P_REVERB_SIZE, 1.0f); sp(e, P_DELAY_MIX, 0.5f); sp(e, P_DELAY_FEEDBACK, 0.8f);
        render(e, 8.0f, st, [&](float, long) {});
        allocs = win.count();
    }
    CHECKF(allocs == 0, "%ld heap allocations during rendering", allocs);
    CHECKF(st.badSamples == 0, "%ld NaN/Inf/out-of-range samples", st.badSamples);
    CHECKF(st.denormalSamples == 0, "%ld denormal output samples", st.denormalSamples);
    const int stateDenormals = e.debugCountDenormals();
    CHECKF(stateDenormals == 0, "%d denormals in DSP state after the tail", stateDenormals);
    std::printf("   %.1f s rendered, peak %.3f, allocations %ld, denormals out %ld / state %d\n",
                st.frames / kSr, (double)st.peak, allocs, st.denormalSamples, stateDenormals);
    CHECKF(writeWav(wavPath), "could not write %s", wavPath);

    // Tail cost must not balloon (a denormal storm shows up as a slow silent tail).
    {
        Stats tail;
        render(e, 10.0f, tail, [&](float, long) {}, false);
        std::printf("   silent tail: %.2f us per 128-frame block\n", tail.seconds / (tail.frames / kBlock) * 1e6);
        CHECK(e.debugCountDenormals() == 0);
    }

    // ---- CPU: worst case 8 voices, all oscillators + noise + ring + sync + FM, 24 dB, every FX -------------------------
    std::printf("== CPU stress\n");
    initPatch(e);
    e.reset();
    sp(e, P_OSC2_LEVEL, 0.7f); sp(e, P_OSC3_LEVEL, 0.5f); sp(e, P_NOISE_LEVEL, 0.1f); sp(e, P_NOISE_TYPE, 1);
    sp(e, P_RING_LEVEL, 0.2f); sp(e, P_SYNC, 1.0f); sp(e, P_FM_AMOUNT, 0.3f); sp(e, P_DRIVE, 0.3f);
    sp(e, P_RESONANCE, 0.6f); sp(e, P_OSC1_PWM_LFO, 0.4f); sp(e, P_OSC1_WAVE, OW_PULSE);
    sp(e, P_DIST_AMOUNT, 0.3f); sp(e, P_EQ_LOW, 3.0f); sp(e, P_EQ_HIGH, 2.0f); sp(e, P_MOD_MODE, MM_CHORUS);
    sp(e, P_DELAY_MIX, 0.3f); sp(e, P_REVERB_MIX, 0.3f); sp(e, P_AUTOPAN_DEPTH, 0.5f);
    for (int n = 0; n < 8; ++n) e.noteOn(48 + n * 3, 0.8f);
    Stats cpu;
    long cpuAllocs;
    {
        AllocWindow win;
        render(e, 20.0f, cpu, [&](float, long) {}, false);
        cpuAllocs = win.count();
    }
    const double audio = cpu.frames / kSr;
    const double load = cpu.seconds / audio * 100.0;
    std::printf("   %d voices, %.1f s audio in %.3f s: %.2f %% of one host core (real-time factor %.0fx)\n",
                e.activeVoiceCount(), audio, cpu.seconds, load, audio / cpu.seconds);
    std::printf("   per 128-frame block: %.1f us (budget at 44.1 kHz: 2902 us)\n", cpu.seconds / (cpu.frames / kBlock) * 1e6);
    CHECK(cpuAllocs == 0);
    CHECK(cpu.badSamples == 0);
    CHECKF(load < 15.0, "host CPU load %.2f %% is suspiciously high", load);

    delete engine;
    return testSummary("test_engine");
}
