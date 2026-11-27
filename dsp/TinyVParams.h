// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV - parameter table.
//
// Single source of truth for every engine parameter: ids, JSON/host keys, display names, ranges, defaults and enum
// option lists. The Move wrapper generates chain_params / ui_hierarchy from this table, the JSON patch format uses the
// keys, and a future VST3/CLAP wrapper can enumerate it directly.
//
// Values exist in two forms:
//   plain       - the musical unit (semitones, cents, dB, enum index, 0..1 amounts). Stored in TinyVPatch and JSON.
//   normalized  - 0..1, what TinyVEngine::setParameter()/getParameter() and plugin hosts use.
// Ints and enums are rounded to the nearest step when denormalized.
//
// Pure C++17, no allocation, no platform headers.
#pragma once

#include <cstdint>
#include <cstring>

namespace tinyv {

enum class ParamType : uint8_t { Float, Int, Enum, Bool };

// Flags
constexpr uint8_t PF_NONE = 0;
constexpr uint8_t PF_NOT_IN_PATCH = 1;   // runtime/host value (tempo): not saved in patches

struct ParamInfo {
    const char* key;      // stable id used in JSON, host keys and the remote UI (never rename)
    const char* name;     // display name
    const char* label;    // <= 8 characters for the Move OLED
    float min, max, def;  // plain units
    ParamType type;
    const char* options;  // enums: "A|B|C" (index = plain value); nullptr otherwise
    const char* unit;     // display unit ("", "st", "ct", "dB", "%", ...)
    uint8_t flags;
};

// Tempo-sync divisions shared by the LFOs, delay, auto-pan and arpeggiator. Values are lengths in quarter-note beats.
constexpr int kNumSyncDivs = 17;
constexpr float kSyncDivBeats[kNumSyncDivs] = {
    1.0f / 12.0f, 0.125f, 1.0f / 6.0f, 0.25f, 1.0f / 3.0f, 0.375f, 0.5f, 2.0f / 3.0f, 0.75f,
    1.0f, 4.0f / 3.0f, 1.5f, 2.0f, 3.0f, 4.0f, 8.0f, 16.0f };
#define TINYV_SYNC_DIVS "1/32T|1/32|1/16T|1/16|1/8T|1/16D|1/8|1/4T|1/8D|1/4|1/2T|1/4D|1/2|1/2D|1 bar|2 bars|4 bars"

// ---- parameter ids -------------------------------------------------------------------------------------------------
// Order is free to change between versions (patches and the host address parameters by key), but keep groups together.
enum ParamId : int {
    // Voice / global
    P_VOLUME = 0,
    P_VOICE_MODE,      // Poly | Mono | Legato
    P_UNISON,          // voices per note 1..8
    P_UNI_DETUNE,
    P_UNI_SPREAD,
    P_GLIDE,
    P_GLIDE_MODE,      // Exp | Linear
    P_GLIDE_AUTO,      // glide only between overlapping (legato) notes
    P_DRIFT,
    P_RAND_DETUNE,     // fixed per-voice, per-oscillator detune offsets (K-Station "random detune")
    P_BEND_RANGE,
    P_OSC_RESET,       // oscillator phases on note-on: Off (free running) or reset to one of 15 start phases
    P_WHEEL_VIB,       // mod wheel -> LFO1 vibrato depth
    P_WHEEL_CUTOFF,    // mod wheel -> filter cutoff

    // Oscillator 1
    P_OSC1_WAVE, P_OSC1_OCT, P_OSC1_SEMI, P_OSC1_CENTS, P_OSC1_PW, P_OSC1_PWM_LFO, P_OSC1_PWM_ENV, P_OSC1_LFO_PITCH, P_OSC1_ENV_PITCH,
    // Oscillator 2
    P_OSC2_WAVE, P_OSC2_OCT, P_OSC2_SEMI, P_OSC2_CENTS, P_OSC2_PW, P_OSC2_PWM_LFO, P_OSC2_PWM_ENV, P_OSC2_LFO_PITCH, P_OSC2_ENV_PITCH,
    // Oscillator 3
    P_OSC3_WAVE, P_OSC3_OCT, P_OSC3_SEMI, P_OSC3_CENTS, P_OSC3_PW, P_OSC3_PWM_LFO, P_OSC3_PWM_ENV, P_OSC3_LFO_PITCH, P_OSC3_ENV_PITCH,

    // Cross-mod and mixer
    P_SYNC,            // osc1 -> osc2 hard sync
    P_FM_AMOUNT,       // osc2 -> osc3 FM
    P_FM_ENV,          // FM envelope -> FM amount
    P_FM_ATTACK, P_FM_DECAY, P_FM_VEL,   // FM envelope (attack / decay to zero) and its velocity depth
    P_OSC1_LEVEL, P_OSC2_LEVEL, P_OSC3_LEVEL,
    P_NOISE_LEVEL, P_NOISE_TYPE, P_RING_LEVEL,

    // Filter
    P_DRIVE,
    P_FILTER_TYPE,     // LP | BP | HP
    P_FILTER_SLOPE,    // 12 dB | 24 dB
    P_CUTOFF, P_RESONANCE, P_KEY_TRACK, P_FILTER_VEL, P_FILTER_ENV, P_FILTER_LFO,

    // Envelopes (1 = amp, 2 = filter/pitch/mod)
    P_ENV1_ATTACK, P_ENV1_DECAY, P_ENV1_SUSTAIN, P_ENV1_RELEASE, P_ENV1_VEL, P_ENV1_TRIGGER,
    P_ENV2_ATTACK, P_ENV2_DECAY, P_ENV2_SUSTAIN, P_ENV2_RELEASE, P_ENV2_VEL, P_ENV2_TRIGGER,

    // LFOs (1 -> pitch, 2 -> PWM/filter)
    P_LFO1_WAVE, P_LFO1_RATE, P_LFO1_SYNC, P_LFO1_KEYSYNC, P_LFO1_DELAY,
    P_LFO2_WAVE, P_LFO2_RATE, P_LFO2_SYNC, P_LFO2_KEYSYNC, P_LFO2_DELAY,

    // Arpeggiator
    P_ARP_ON, P_ARP_MODE, P_ARP_OCTAVES, P_ARP_RATE, P_ARP_GATE,

    // FX 1: distortion
    P_DIST_AMOUNT, P_DIST_TYPE, P_DIST_TONE,
    // FX 2: EQ
    P_EQ_LOW, P_EQ_HIGH,
    // FX 3: chorus / phaser
    P_MOD_MODE, P_MOD_RATE, P_MOD_DEPTH, P_MOD_FEEDBACK, P_MOD_MIX,
    // FX 4: delay
    P_DELAY_MIX, P_DELAY_TIME, P_DELAY_SYNC, P_DELAY_FEEDBACK, P_DELAY_PINGPONG, P_DELAY_DAMP,
    P_DELAY_RATIO,     // left : right delay time ratio (K-Station style; 1/Off = right line off)
    P_DELAY_WIDTH,     // 1 = each line to its own side, 0 = both lines mixed to the centre
    // FX 5: reverb
    P_REVERB_MIX, P_REVERB_SIZE, P_REVERB_DAMP,
    // FX 6: pan
    P_PAN, P_AUTOPAN_DEPTH, P_AUTOPAN_RATE, P_AUTOPAN_SYNC,

    // Host / runtime
    P_TEMPO,

    P_COUNT
};

// Enum option indices used by the engine
enum VoiceMode { VM_POLY = 0, VM_MONO = 1, VM_LEGATO = 2 };
enum OscWave { OW_SINE = 0, OW_TRI = 1, OW_SAW = 2, OW_PULSE = 3 };
enum FilterType { FT_LP = 0, FT_BP = 1, FT_HP = 2 };
enum LfoWave { LW_SINE = 0, LW_TRI = 1, LW_SAW = 2, LW_SQUARE = 3, LW_SH = 4 };
enum ArpMode { AM_UP = 0, AM_DOWN = 1, AM_UPDOWN = 2, AM_RANDOM = 3, AM_PLAYED = 4, AM_CHORD = 5, AM_UPDOWN2 = 6 };
constexpr int kNumArpModes = 7;
enum ModMode { MM_OFF = 0, MM_CHORUS = 1, MM_PHASER = 2 };

#define TINYV_OSC_PARAMS(n) \
    { "osc" #n "_wave", "Osc" #n " Wave", "O" #n "Wave", 0, 3, 2, ParamType::Enum, "Sine|Tri|Saw|Pulse", "", PF_NONE }, \
    { "osc" #n "_oct", "Osc" #n " Octave", "O" #n "Oct", -2, 2, 0, ParamType::Int, nullptr, "oct", PF_NONE }, \
    { "osc" #n "_semi", "Osc" #n " Semitone", "O" #n "Semi", -12, 12, 0, ParamType::Int, nullptr, "st", PF_NONE }, \
    { "osc" #n "_cents", "Osc" #n " Detune", "O" #n "Fine", -50, 50, 0, ParamType::Float, nullptr, "ct", PF_NONE }, \
    { "osc" #n "_pw", "Osc" #n " Pulse Width", "O" #n "PW", 0.02f, 0.98f, 0.5f, ParamType::Float, nullptr, "", PF_NONE }, \
    { "osc" #n "_pwm_lfo", "Osc" #n " PWM LFO2", "O" #n "PmLf", -1, 1, 0, ParamType::Float, nullptr, "", PF_NONE }, \
    { "osc" #n "_pwm_env", "Osc" #n " PWM Env2", "O" #n "PmEn", -1, 1, 0, ParamType::Float, nullptr, "", PF_NONE }, \
    { "osc" #n "_lfo_pitch", "Osc" #n " LFO1 Pitch", "O" #n "LfoP", -1, 1, 0, ParamType::Float, nullptr, "", PF_NONE }, \
    { "osc" #n "_env_pitch", "Osc" #n " Env2 Pitch", "O" #n "EnvP", -1, 1, 0, ParamType::Float, nullptr, "", PF_NONE }

constexpr ParamInfo kParams[P_COUNT] = {
    { "volume", "Volume", "Volume", 0, 1, 0.7f, ParamType::Float, nullptr, "", PF_NONE },
    { "voice_mode", "Voice Mode", "Mode", 0, 2, 0, ParamType::Enum, "Poly|Mono|Legato", "", PF_NONE },
    { "unison", "Unison Voices", "Unison", 1, 8, 1, ParamType::Int, nullptr, "", PF_NONE },
    { "uni_detune", "Unison Detune", "UniDet", 0, 1, 0.25f, ParamType::Float, nullptr, "", PF_NONE },
    { "uni_spread", "Unison Spread", "Spread", 0, 1, 0.7f, ParamType::Float, nullptr, "", PF_NONE },
    { "glide", "Portamento", "Glide", 0, 1, 0, ParamType::Float, nullptr, "", PF_NONE },
    { "glide_mode", "Glide Mode", "GlMode", 0, 1, 0, ParamType::Enum, "Exp|Linear", "", PF_NONE },
    { "glide_auto", "Auto Glide", "AutoGl", 0, 1, 0, ParamType::Bool, "Off|On", "", PF_NONE },
    { "drift", "VCO Drift", "Drift", 0, 1, 0.15f, ParamType::Float, nullptr, "", PF_NONE },
    { "rand_detune", "Random Detune", "RndDet", 0, 1, 0, ParamType::Float, nullptr, "", PF_NONE },
    { "bend_range", "Bend Range", "Bend", 0, 12, 2, ParamType::Int, nullptr, "st", PF_NONE },
    { "osc_reset", "Osc Phase Reset", "OscRst", 0, 15, 0, ParamType::Enum,
      "Off|0deg|24deg|48deg|72deg|96deg|120deg|144deg|168deg|192deg|216deg|240deg|264deg|288deg|312deg|336deg", "", PF_NONE },
    { "wheel_vib", "Wheel Vibrato", "WhlVib", 0, 1, 0.3f, ParamType::Float, nullptr, "", PF_NONE },
    { "wheel_cutoff", "Wheel Cutoff", "WhlCut", -1, 1, 0, ParamType::Float, nullptr, "", PF_NONE },

    TINYV_OSC_PARAMS(1),
    TINYV_OSC_PARAMS(2),
    TINYV_OSC_PARAMS(3),

    { "sync", "Osc1>2 Sync", "Sync", 0, 1, 0, ParamType::Bool, "Off|On", "", PF_NONE },
    { "fm_amount", "Osc2>3 FM", "FM", 0, 1, 0, ParamType::Float, nullptr, "", PF_NONE },
    { "fm_env", "FM Env Depth", "FMEnv", -1, 1, 0, ParamType::Float, nullptr, "", PF_NONE },
    { "fm_attack", "FM Env Attack", "FMAtk", 0, 1, 0, ParamType::Float, nullptr, "", PF_NONE },
    { "fm_decay", "FM Env Decay", "FMDec", 0, 1, 0.5f, ParamType::Float, nullptr, "", PF_NONE },
    { "fm_vel", "FM Velocity", "FMVel", -1, 1, 0, ParamType::Float, nullptr, "", PF_NONE },
    { "osc1_level", "Osc1 Level", "O1Lvl", 0, 1, 0.8f, ParamType::Float, nullptr, "", PF_NONE },
    { "osc2_level", "Osc2 Level", "O2Lvl", 0, 1, 0, ParamType::Float, nullptr, "", PF_NONE },
    { "osc3_level", "Osc3 Level", "O3Lvl", 0, 1, 0, ParamType::Float, nullptr, "", PF_NONE },
    { "noise_level", "Noise Level", "Noise", 0, 1, 0, ParamType::Float, nullptr, "", PF_NONE },
    { "noise_type", "Noise Type", "NType", 0, 1, 0, ParamType::Enum, "White|Pink", "", PF_NONE },
    { "ring_level", "Ring Mod Level", "Ring", 0, 1, 0, ParamType::Float, nullptr, "", PF_NONE },

    { "drive", "Filter Drive", "Drive", 0, 1, 0, ParamType::Float, nullptr, "", PF_NONE },
    { "filter_type", "Filter Type", "FType", 0, 2, 0, ParamType::Enum, "LP|BP|HP", "", PF_NONE },
    { "filter_slope", "Filter Slope", "Slope", 0, 1, 1, ParamType::Enum, "12dB|24dB", "", PF_NONE },
    { "cutoff", "Cutoff", "Cutoff", 0, 1, 0.65f, ParamType::Float, nullptr, "", PF_NONE },
    { "resonance", "Resonance", "Reso", 0, 1, 0.15f, ParamType::Float, nullptr, "", PF_NONE },
    { "key_track", "Key Tracking", "KeyTrk", 0, 1, 0.5f, ParamType::Float, nullptr, "", PF_NONE },
    { "filter_vel", "Filter Velocity", "FltVel", 0, 1, 0.3f, ParamType::Float, nullptr, "", PF_NONE },
    { "filter_env", "Filter Env2 Depth", "FltEnv", -1, 1, 0.5646f, ParamType::Float, nullptr, "", PF_NONE },
    { "filter_lfo", "Filter LFO2 Depth", "FltLfo", -1, 1, 0, ParamType::Float, nullptr, "", PF_NONE },

    { "env1_attack", "Amp Attack", "AAtk", 0, 1, 0.0174f, ParamType::Float, nullptr, "", PF_NONE },
    { "env1_decay", "Amp Decay", "ADec", 0, 1, 0.4341f, ParamType::Float, nullptr, "", PF_NONE },
    { "env1_sustain", "Amp Sustain", "ASus", 0, 1, 0.8f, ParamType::Float, nullptr, "", PF_NONE },
    { "env1_release", "Amp Release", "ARel", 0, 1, 0.3039f, ParamType::Float, nullptr, "", PF_NONE },
    { "env1_vel", "Amp Velocity", "AVel", -1, 1, 0.5f, ParamType::Float, nullptr, "", PF_NONE },
    { "env1_trigger", "Amp Env Trigger", "ATrig", 0, 1, 1, ParamType::Enum, "Single|Multi", "", PF_NONE },
    { "env2_attack", "Mod Attack", "MAtk", 0, 1, 0.0174f, ParamType::Float, nullptr, "", PF_NONE },
    { "env2_decay", "Mod Decay", "MDec", 0, 1, 0.3907f, ParamType::Float, nullptr, "", PF_NONE },
    { "env2_sustain", "Mod Sustain", "MSus", 0, 1, 0.3f, ParamType::Float, nullptr, "", PF_NONE },
    { "env2_release", "Mod Release", "MRel", 0, 1, 0.3039f, ParamType::Float, nullptr, "", PF_NONE },
    { "env2_vel", "Mod Velocity", "MVel", -1, 1, 0, ParamType::Float, nullptr, "", PF_NONE },
    { "env2_trigger", "Mod Env Trigger", "MTrig", 0, 1, 1, ParamType::Enum, "Single|Multi", "", PF_NONE },

    { "lfo1_wave", "LFO1 Wave", "L1Wave", 0, 4, 1, ParamType::Enum, "Sine|Tri|Saw|Square|S&H", "", PF_NONE },
    { "lfo1_rate", "LFO1 Rate", "L1Rate", 0, 1, 0.4343f, ParamType::Float, nullptr, "", PF_NONE },
    { "lfo1_sync", "LFO1 Sync", "L1Sync", 0, kNumSyncDivs, 0, ParamType::Enum, "Off|" TINYV_SYNC_DIVS, "", PF_NONE },
    { "lfo1_keysync", "LFO1 Key Sync", "L1Key", 0, 1, 0, ParamType::Bool, "Off|On", "", PF_NONE },
    { "lfo1_delay", "LFO1 Delay", "L1Dly", 0, 1, 0, ParamType::Float, nullptr, "", PF_NONE },
    { "lfo2_wave", "LFO2 Wave", "L2Wave", 0, 4, 1, ParamType::Enum, "Sine|Tri|Saw|Square|S&H", "", PF_NONE },
    { "lfo2_rate", "LFO2 Rate", "L2Rate", 0, 1, 0.354f, ParamType::Float, nullptr, "", PF_NONE },
    { "lfo2_sync", "LFO2 Sync", "L2Sync", 0, kNumSyncDivs, 0, ParamType::Enum, "Off|" TINYV_SYNC_DIVS, "", PF_NONE },
    { "lfo2_keysync", "LFO2 Key Sync", "L2Key", 0, 1, 0, ParamType::Bool, "Off|On", "", PF_NONE },
    { "lfo2_delay", "LFO2 Delay", "L2Dly", 0, 1, 0, ParamType::Float, nullptr, "", PF_NONE },

    { "arp_on", "Arpeggiator", "Arp", 0, 1, 0, ParamType::Bool, "Off|On", "", PF_NONE },
    { "arp_mode", "Arp Mode", "ArpMode", 0, kNumArpModes - 1, 0, ParamType::Enum, "Up|Down|Up/Down|Random|Played|Chord|Up/Down 2", "", PF_NONE },
    { "arp_octaves", "Arp Octaves", "ArpOct", 1, 4, 1, ParamType::Int, nullptr, "", PF_NONE },
    { "arp_rate", "Arp Rate", "ArpRate", 0, kNumSyncDivs - 1, 3, ParamType::Enum, TINYV_SYNC_DIVS, "", PF_NONE },
    { "arp_gate", "Arp Gate", "ArpGate", 0.05f, 1, 0.5f, ParamType::Float, nullptr, "", PF_NONE },

    { "dist_amount", "Distortion", "Dist", 0, 1, 0, ParamType::Float, nullptr, "", PF_NONE },
    { "dist_type", "Distortion Type", "DstType", 0, 1, 0, ParamType::Enum, "Soft|Hard", "", PF_NONE },
    { "dist_tone", "Distortion Tone", "DstTone", 0, 1, 0.7f, ParamType::Float, nullptr, "", PF_NONE },
    { "eq_low", "EQ Low", "EQLow", -12, 12, 0, ParamType::Float, nullptr, "dB", PF_NONE },
    { "eq_high", "EQ High", "EQHigh", -12, 12, 0, ParamType::Float, nullptr, "dB", PF_NONE },
    { "mod_mode", "Chorus/Phaser", "ModFX", 0, 2, 0, ParamType::Enum, "Off|Chorus|Phaser", "", PF_NONE },
    { "mod_rate", "Mod FX Rate", "ModRate", 0, 1, 0.2279f, ParamType::Float, nullptr, "", PF_NONE },
    { "mod_depth", "Mod FX Depth", "ModDep", 0, 1, 0.5f, ParamType::Float, nullptr, "", PF_NONE },
    { "mod_feedback", "Mod FX Feedback", "ModFb", 0, 1, 0.2f, ParamType::Float, nullptr, "", PF_NONE },
    { "mod_mix", "Mod FX Mix", "ModMix", 0, 1, 0.5f, ParamType::Float, nullptr, "", PF_NONE },
    { "delay_mix", "Delay Mix", "DlyMix", 0, 1, 0, ParamType::Float, nullptr, "", PF_NONE },
    { "delay_time", "Delay Time", "DlyTime", 0, 1, 0.4f, ParamType::Float, nullptr, "", PF_NONE },
    { "delay_sync", "Delay Sync", "DlySync", 0, kNumSyncDivs, 9, ParamType::Enum, "Off|" TINYV_SYNC_DIVS, "", PF_NONE },
    { "delay_feedback", "Delay Feedback", "DlyFb", 0, 1, 0.35f, ParamType::Float, nullptr, "", PF_NONE },
    { "delay_pingpong", "Ping-Pong", "PngPong", 0, 1, 1, ParamType::Bool, "Off|On", "", PF_NONE },
    { "delay_damp", "Delay Damping", "DlyDamp", 0, 1, 0.4f, ParamType::Float, nullptr, "", PF_NONE },
    { "delay_ratio", "Delay L/R Ratio", "DlyRat", 0, 11, 0, ParamType::Enum,
      "1/1|4/3|3/4|3/2|2/3|2/1|1/2|3/1|1/3|4/1|1/4|1/Off", "", PF_NONE },
    { "delay_width", "Delay Width", "DlyWid", 0, 1, 1, ParamType::Float, nullptr, "", PF_NONE },
    { "reverb_mix", "Reverb Mix", "RevMix", 0, 1, 0, ParamType::Float, nullptr, "", PF_NONE },
    { "reverb_size", "Reverb Size", "RevSize", 0, 1, 0.6f, ParamType::Float, nullptr, "", PF_NONE },
    { "reverb_damp", "Reverb Damping", "RevDamp", 0, 1, 0.4f, ParamType::Float, nullptr, "", PF_NONE },
    { "pan", "Pan", "Pan", -1, 1, 0, ParamType::Float, nullptr, "", PF_NONE },
    { "autopan_depth", "Auto-Pan Depth", "APDepth", 0, 1, 0, ParamType::Float, nullptr, "", PF_NONE },
    { "autopan_rate", "Auto-Pan Rate", "APRate", 0, 1, 0.3f, ParamType::Float, nullptr, "", PF_NONE },
    { "autopan_sync", "Auto-Pan Sync", "APSync", 0, kNumSyncDivs, 0, ParamType::Enum, "Off|" TINYV_SYNC_DIVS, "", PF_NONE },

    { "tempo", "Tempo", "Tempo", 20, 300, 120, ParamType::Float, nullptr, "bpm", PF_NOT_IN_PATCH },
};

#undef TINYV_OSC_PARAMS

// A short initializer list would silently zero-fill the tail of kParams: every slot must be filled, in enum order.
constexpr bool paramTableComplete()
{
    for (int i = 0; i < P_COUNT; ++i)
        if (kParams[i].key == nullptr || !(kParams[i].max >= kParams[i].min)) return false;
    return true;
}
static_assert(paramTableComplete(), "kParams is missing entries");
static_assert(kParams[P_TEMPO].key[0] == 't' && kParams[P_OSC3_ENV_PITCH].key[3] == '3', "kParams out of enum order");

// ---- helpers --------------------------------------------------------------------------------------------------------
inline bool paramIsStepped(int id) { return kParams[id].type != ParamType::Float; }

inline float clampPlain(int id, float v)
{
    const ParamInfo& p = kParams[id];
    if (!(v >= p.min)) v = p.min;   // also catches NaN
    if (v > p.max) v = p.max;
    if (paramIsStepped(id)) v = static_cast<float>(static_cast<int>(v + (v >= 0 ? 0.5f : -0.5f)));
    return v;
}

inline float toNormalized(int id, float plain)
{
    const ParamInfo& p = kParams[id];
    const float v = clampPlain(id, plain);
    return p.max > p.min ? (v - p.min) / (p.max - p.min) : 0.0f;
}

inline float fromNormalized(int id, float norm)
{
    const ParamInfo& p = kParams[id];
    if (!(norm >= 0.0f)) norm = 0.0f;
    if (norm > 1.0f) norm = 1.0f;
    return clampPlain(id, p.min + norm * (p.max - p.min));
}

inline int findParam(const char* key)
{
    if (!key) return -1;
    for (int i = 0; i < P_COUNT; ++i)
        if (std::strcmp(kParams[i].key, key) == 0) return i;
    return -1;
}

// Length-delimited variant (keys inside JSON text are not NUL terminated).
inline int findParamN(const char* key, size_t len)
{
    if (!key) return -1;
    for (int i = 0; i < P_COUNT; ++i)
        if (std::strlen(kParams[i].key) == len && std::memcmp(kParams[i].key, key, len) == 0) return i;
    return -1;
}

inline int enumOptionCount(int id)
{
    const char* o = kParams[id].options;
    if (!o) return 0;
    int n = 1;
    for (; *o; ++o) if (*o == '|') ++n;
    return n;
}

// Copies option `index` of an enum/bool parameter into buf (NUL terminated). Returns length or -1.
inline int enumOptionName(int id, int index, char* buf, int cap)
{
    const char* o = kParams[id].options;
    if (!o || !buf || cap < 1 || index < 0) return -1;
    for (int i = 0; i < index; ++i) {
        while (*o && *o != '|') ++o;
        if (!*o) return -1;
        ++o;
    }
    int n = 0;
    while (o[n] && o[n] != '|' && n < cap - 1) { buf[n] = o[n]; ++n; }
    buf[n] = 0;
    return n;
}

} // namespace tinyv
