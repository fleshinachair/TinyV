// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV - factory programs. All sounds and names are original to TinyV.
// Each program starts from the parameter defaults (TinyVParams.h) and sets only what differs. `volume` is the
// per-program level trim, calibrated by tests/test_presets.cpp so the bank plays at a consistent loudness.
#include "FactoryPresets.h"

namespace tinyv {

namespace {

using Fn = void (*)(TinyVPatch&);
struct Def { const char* name; const char* category; Fn build; };

// Shorthands
inline void S(TinyVPatch& p, int id, float v) { p.set(id, v); }
void supersaw(TinyVPatch& p, int unison, float detune)
{
    S(p, P_UNISON, static_cast<float>(unison)); S(p, P_UNI_DETUNE, detune); S(p, P_UNI_SPREAD, 1.0f);
    S(p, P_OSC1_WAVE, OW_SAW); S(p, P_OSC1_LEVEL, 0.75f);
    S(p, P_OSC2_WAVE, OW_SAW); S(p, P_OSC2_LEVEL, 0.6f); S(p, P_OSC2_CENTS, 11.0f);
}

// ---- Leads -------------------------------------------------------------------------------------------------------------
void neonSupersaw(TinyVPatch& p)
{
    supersaw(p, 4, 0.55f);
    S(p, P_VOICE_MODE, VM_POLY); S(p, P_CUTOFF, 0.78f); S(p, P_RESONANCE, 0.2f); S(p, P_FILTER_ENV, 0.4160f);
    S(p, P_ENV1_ATTACK, 0.1302f); S(p, P_ENV1_RELEASE, 0.5383f); S(p, P_ENV2_DECAY, 0.5209f);
    S(p, P_DELAY_MIX, 0.22f); S(p, P_DELAY_SYNC, 9); S(p, P_DELAY_FEEDBACK, 0.4f);
    S(p, P_REVERB_MIX, 0.1963f); S(p, P_REVERB_SIZE, 0.7f); S(p, P_VOLUME, 0.527f);
}
void gatekeeperLead(TinyVPatch& p)
{
    S(p, P_VOICE_MODE, VM_LEGATO); S(p, P_GLIDE, 0.18f); S(p, P_GLIDE_AUTO, 1);
    S(p, P_OSC1_WAVE, OW_PULSE); S(p, P_OSC1_PW, 0.35f); S(p, P_OSC1_PWM_LFO, 0.2250f);
    S(p, P_OSC2_WAVE, OW_SAW); S(p, P_OSC2_LEVEL, 0.6f); S(p, P_OSC2_OCT, 1); S(p, P_OSC2_CENTS, -6);
    S(p, P_CUTOFF, 0.62f); S(p, P_RESONANCE, 0.3f); S(p, P_FILTER_ENV, 0.5646f); S(p, P_ENV2_DECAY, 0.4775f);
    S(p, P_LFO1_RATE, 0.6349f); S(p, P_LFO1_DELAY, 0.3536f); S(p, P_OSC1_LFO_PITCH, 0.1423f); S(p, P_OSC2_LFO_PITCH, 0.1423f);
    S(p, P_LFO2_RATE, 0.5707f);
    S(p, P_DELAY_MIX, 0.25f); S(p, P_DELAY_SYNC, 9); S(p, P_REVERB_MIX, 0.1337f); S(p, P_VOLUME, 0.66f);
}
void syncScreamer(TinyVPatch& p)
{
    S(p, P_VOICE_MODE, VM_MONO); S(p, P_GLIDE, 0.12f);
    S(p, P_SYNC, 1); S(p, P_OSC1_LEVEL, 0.0f); S(p, P_OSC2_LEVEL, 0.85f); S(p, P_OSC2_WAVE, OW_SAW);
    S(p, P_OSC2_ENV_PITCH, 0.4494f); S(p, P_ENV2_ATTACK, 0.0f); S(p, P_ENV2_DECAY, 0.573f); S(p, P_ENV2_SUSTAIN, 0.15f);
    S(p, P_OSC3_WAVE, OW_SAW); S(p, P_OSC3_LEVEL, 0.35f); S(p, P_OSC3_CENTS, 8);
    S(p, P_CUTOFF, 0.75f); S(p, P_RESONANCE, 0.15f); S(p, P_FILTER_ENV, 0.4481f); S(p, P_DRIVE, 0.35f);
    S(p, P_DIST_AMOUNT, 0.2f); S(p, P_DELAY_MIX, 0.2f); S(p, P_DELAY_SYNC, 7); S(p, P_REVERB_MIX, 0.1003f);
    S(p, P_VOLUME, 0.74f);
}
void hollowSquare(TinyVPatch& p)
{
    S(p, P_VOICE_MODE, VM_MONO); S(p, P_GLIDE, 0.2f); S(p, P_GLIDE_MODE, 1);
    S(p, P_OSC1_WAVE, OW_PULSE); S(p, P_OSC1_PW, 0.5f);
    S(p, P_OSC2_WAVE, OW_PULSE); S(p, P_OSC2_LEVEL, 0.5f); S(p, P_OSC2_OCT, -1); S(p, P_OSC2_PW, 0.25f);
    S(p, P_CUTOFF, 0.55f); S(p, P_RESONANCE, 0.25f); S(p, P_FILTER_ENV, 0.5313f); S(p, P_FILTER_SLOPE, 0);
    S(p, P_LFO1_RATE, 0.6188f); S(p, P_LFO1_DELAY, 0.4243f); S(p, P_OSC1_LFO_PITCH, 0.1260f);
    S(p, P_MOD_MODE, MM_CHORUS); S(p, P_MOD_MIX, 0.35f); S(p, P_REVERB_MIX, 0.1337f); S(p, P_VOLUME, 0.64f);
}
void euphoricLead(TinyVPatch& p)
{
    supersaw(p, 3, 0.4f);
    S(p, P_OSC3_WAVE, OW_SAW); S(p, P_OSC3_LEVEL, 0.4f); S(p, P_OSC3_OCT, 1);
    S(p, P_CUTOFF, 0.7f); S(p, P_FILTER_ENV, 0.5092f); S(p, P_ENV2_DECAY, 0.5383f); S(p, P_ENV1_RELEASE, 0.5209f);
    S(p, P_MOD_MODE, MM_CHORUS); S(p, P_MOD_MIX, 0.3f); S(p, P_DELAY_MIX, 0.3f); S(p, P_DELAY_SYNC, 9);
    S(p, P_DELAY_FEEDBACK, 0.45f); S(p, P_REVERB_MIX, 0.2911f); S(p, P_REVERB_SIZE, 0.8f); S(p, P_VOLUME, 0.492f);
}
void portamentoSine(TinyVPatch& p)
{
    S(p, P_VOICE_MODE, VM_LEGATO); S(p, P_GLIDE, 0.3f); S(p, P_GLIDE_AUTO, 1);
    S(p, P_OSC1_WAVE, OW_SINE); S(p, P_OSC1_LEVEL, 0.9f);
    S(p, P_OSC2_WAVE, OW_TRI); S(p, P_OSC2_LEVEL, 0.3f); S(p, P_OSC2_OCT, 1);
    S(p, P_CUTOFF, 0.85f); S(p, P_FILTER_ENV, 0.0f); S(p, P_RESONANCE, 0.0f);
    S(p, P_LFO1_RATE, 0.6349f); S(p, P_LFO1_DELAY, 0.3889f); S(p, P_OSC1_LFO_PITCH, 0.1577f); S(p, P_OSC2_LFO_PITCH, 0.1577f);
    S(p, P_ENV1_ATTACK, 0.2604f); S(p, P_ENV1_RELEASE, 0.5209f);
    S(p, P_DELAY_MIX, 0.3f); S(p, P_DELAY_SYNC, 10); S(p, P_REVERB_MIX, 0.2005f); S(p, P_VOLUME, 0.79f);
}
void fmGlassLead(TinyVPatch& p)
{
    S(p, P_OSC1_LEVEL, 0.0f);
    S(p, P_OSC2_WAVE, OW_SINE); S(p, P_OSC2_LEVEL, 0.0f); S(p, P_OSC2_OCT, 1);
    S(p, P_OSC3_WAVE, OW_SINE); S(p, P_OSC3_LEVEL, 0.9f);
    S(p, P_FM_AMOUNT, 0.1338f); S(p, P_FM_ENV, 0.2193f); S(p, P_FM_ATTACK, 0.0f); S(p, P_FM_DECAY, 0.5383f);
    S(p, P_CUTOFF, 0.9f); S(p, P_FILTER_ENV, 0.0f); S(p, P_RESONANCE, 0.0f);
    S(p, P_ENV1_DECAY, 0.6511f); S(p, P_ENV1_SUSTAIN, 0.55f); S(p, P_ENV1_RELEASE, 0.5643f);
    S(p, P_MOD_MODE, MM_CHORUS); S(p, P_MOD_MIX, 0.3f); S(p, P_REVERB_MIX, 0.2339f); S(p, P_VOLUME, 0.62f);
}
void detunedAnthem(TinyVPatch& p)
{
    supersaw(p, 8, 0.7f);
    S(p, P_VOICE_MODE, VM_MONO); S(p, P_GLIDE, 0.15f); S(p, P_GLIDE_AUTO, 1);
    S(p, P_CUTOFF, 0.72f); S(p, P_FILTER_ENV, 0.4762f); S(p, P_RESONANCE, 0.25f);
    S(p, P_DRIVE, 0.2f); S(p, P_EQ_LOW, -3.0f); S(p, P_EQ_HIGH, 2.0f);
    S(p, P_DELAY_MIX, 0.25f); S(p, P_DELAY_SYNC, 9); S(p, P_REVERB_MIX, 0.2005f); S(p, P_VOLUME, 0.776f);
}

// ---- Pads --------------------------------------------------------------------------------------------------------------
void supersawDawn(TinyVPatch& p)
{
    supersaw(p, 4, 0.6f);
    S(p, P_ENV1_ATTACK, 0.5209f); S(p, P_ENV1_RELEASE, 0.6511f); S(p, P_ENV1_SUSTAIN, 0.9f);
    S(p, P_CUTOFF, 0.6f); S(p, P_FILTER_ENV, 0.4932f); S(p, P_ENV2_ATTACK, 0.6077f); S(p, P_ENV2_DECAY, 0.6945f); S(p, P_ENV2_SUSTAIN, 0.5f);
    S(p, P_MOD_MODE, MM_CHORUS); S(p, P_MOD_MIX, 0.4f); S(p, P_REVERB_MIX, 0.3575f); S(p, P_REVERB_SIZE, 0.85f);
    S(p, P_VOLUME, 0.65f);
}
void velvetStrings(TinyVPatch& p)
{
    S(p, P_OSC1_WAVE, OW_SAW); S(p, P_OSC2_WAVE, OW_SAW); S(p, P_OSC2_LEVEL, 0.7f); S(p, P_OSC2_CENTS, -9);
    S(p, P_OSC3_WAVE, OW_PULSE); S(p, P_OSC3_LEVEL, 0.3f); S(p, P_OSC3_OCT, 1); S(p, P_OSC3_PWM_LFO, 0.3600f);
    S(p, P_ENV1_ATTACK, 0.5383f); S(p, P_ENV1_RELEASE, 0.6251f); S(p, P_ENV1_SUSTAIN, 0.85f);
    S(p, P_CUTOFF, 0.62f); S(p, P_FILTER_SLOPE, 0); S(p, P_FILTER_ENV, 0.0f); S(p, P_KEY_TRACK, 0.7f);
    S(p, P_LFO1_RATE, 0.5546f); S(p, P_OSC1_LFO_PITCH, 0.0896f); S(p, P_OSC2_LFO_PITCH, -0.0896f);
    S(p, P_MOD_MODE, MM_CHORUS); S(p, P_MOD_MIX, 0.6f); S(p, P_MOD_DEPTH, 0.7f); S(p, P_EQ_LOW, -2.0f);
    S(p, P_REVERB_MIX, 0.2673f); S(p, P_VOLUME, 0.57f);
}
void warmAnalogPad(TinyVPatch& p)
{
    S(p, P_OSC1_WAVE, OW_SAW); S(p, P_OSC2_WAVE, OW_PULSE); S(p, P_OSC2_LEVEL, 0.6f); S(p, P_OSC2_CENTS, 7);
    S(p, P_OSC2_PWM_LFO, 0.3150f); S(p, P_DRIFT, 0.5f);
    S(p, P_CUTOFF, 0.45f); S(p, P_RESONANCE, 0.25f); S(p, P_FILTER_ENV, 0.5313f);
    S(p, P_ENV2_ATTACK, 0.5903f); S(p, P_ENV2_DECAY, 0.6945f); S(p, P_ENV2_SUSTAIN, 0.4f);
    S(p, P_ENV1_ATTACK, 0.4775f); S(p, P_ENV1_RELEASE, 0.6077f);
    S(p, P_LFO2_RATE, 0.3941f); S(p, P_FILTER_LFO, 0.4000f);
    S(p, P_REVERB_MIX, 0.2339f); S(p, P_VOLUME, 0.46f);
}
void phaseDriftPad(TinyVPatch& p)
{
    supersaw(p, 2, 0.35f);
    S(p, P_ENV1_ATTACK, 0.5383f); S(p, P_ENV1_RELEASE, 0.6511f);
    S(p, P_CUTOFF, 0.66f); S(p, P_FILTER_ENV, 0.0f);
    S(p, P_MOD_MODE, MM_PHASER); S(p, P_MOD_RATE, 0.0912f); S(p, P_MOD_DEPTH, 0.8f); S(p, P_MOD_FEEDBACK, 0.55f); S(p, P_MOD_MIX, 0.8f);
    S(p, P_AUTOPAN_DEPTH, 0.35f); S(p, P_AUTOPAN_RATE, 0.25f);
    S(p, P_REVERB_MIX, 0.3233f); S(p, P_REVERB_SIZE, 0.75f); S(p, P_VOLUME, 0.555f);
}
void glacierChoir(TinyVPatch& p)
{
    S(p, P_OSC1_WAVE, OW_TRI); S(p, P_OSC1_LEVEL, 0.8f);
    S(p, P_OSC2_WAVE, OW_PULSE); S(p, P_OSC2_LEVEL, 0.45f); S(p, P_OSC2_PW, 0.2f); S(p, P_OSC2_OCT, 1); S(p, P_OSC2_PWM_LFO, 0.2700f);
    S(p, P_NOISE_LEVEL, 0.08f); S(p, P_NOISE_TYPE, 1);
    S(p, P_FILTER_TYPE, FT_BP); S(p, P_FILTER_SLOPE, 0); S(p, P_CUTOFF, 0.62f); S(p, P_RESONANCE, 0.45f); S(p, P_FILTER_ENV, 0.0f);
    S(p, P_FILTER_LFO, 0.4579f); S(p, P_LFO2_RATE, 0.3139f);
    S(p, P_ENV1_ATTACK, 0.6077f); S(p, P_ENV1_RELEASE, 0.6945f);
    S(p, P_MOD_MODE, MM_CHORUS); S(p, P_MOD_MIX, 0.5f); S(p, P_REVERB_MIX, 0.4173f); S(p, P_REVERB_SIZE, 0.95f);
    S(p, P_VOLUME, 1.00f);
}
void pwmEnsemble(TinyVPatch& p)
{
    S(p, P_UNISON, 2); S(p, P_UNI_DETUNE, 0.3f);
    S(p, P_OSC1_WAVE, OW_PULSE); S(p, P_OSC1_PWM_LFO, 0.4500f);
    S(p, P_OSC2_WAVE, OW_PULSE); S(p, P_OSC2_LEVEL, 0.7f); S(p, P_OSC2_PWM_LFO, -0.4050f); S(p, P_OSC2_CENTS, 5);
    S(p, P_LFO2_RATE, 0.4102f);
    S(p, P_ENV1_ATTACK, 0.4341f); S(p, P_ENV1_RELEASE, 0.6077f); S(p, P_CUTOFF, 0.58f); S(p, P_FILTER_ENV, 0.4481f);
    S(p, P_MOD_MODE, MM_CHORUS); S(p, P_MOD_MIX, 0.45f); S(p, P_REVERB_MIX, 0.2339f); S(p, P_VOLUME, 0.405f);
}
void sunsetSweep(TinyVPatch& p)
{
    supersaw(p, 3, 0.45f);
    S(p, P_CUTOFF, 0.35f); S(p, P_RESONANCE, 0.55f); S(p, P_FILTER_ENV, 0.0f);
    S(p, P_FILTER_LFO, 0.6542f); S(p, P_LFO2_WAVE, LW_TRI); S(p, P_LFO2_SYNC, 15); S(p, P_LFO2_KEYSYNC, 1);
    S(p, P_ENV1_ATTACK, 0.4775f); S(p, P_ENV1_RELEASE, 0.6511f);
    S(p, P_DELAY_MIX, 0.2f); S(p, P_DELAY_SYNC, 10); S(p, P_REVERB_MIX, 0.3008f); S(p, P_VOLUME, 0.426f);
}
void darkMatterPad(TinyVPatch& p)
{
    S(p, P_OSC1_WAVE, OW_SAW); S(p, P_OSC1_OCT, -1);
    S(p, P_OSC2_WAVE, OW_SAW); S(p, P_OSC2_LEVEL, 0.6f); S(p, P_OSC2_SEMI, 7); S(p, P_OSC2_OCT, -1); S(p, P_OSC2_CENTS, 4);
    S(p, P_RING_LEVEL, 0.15f); S(p, P_NOISE_LEVEL, 0.05f);
    S(p, P_CUTOFF, 0.38f); S(p, P_RESONANCE, 0.4f); S(p, P_FILTER_ENV, 0.0f); S(p, P_FILTER_LFO, 0.4309f); S(p, P_LFO2_RATE, 0.2738f);
    S(p, P_ENV1_ATTACK, 0.6251f); S(p, P_ENV1_RELEASE, 0.7379f);
    S(p, P_MOD_MODE, MM_PHASER); S(p, P_MOD_RATE, 0.0608f); S(p, P_MOD_MIX, 0.5f);
    S(p, P_REVERB_MIX, 0.3793f); S(p, P_REVERB_SIZE, 0.9f); S(p, P_REVERB_DAMP, 0.65f); S(p, P_VOLUME, 0.452f);
}

// ---- Basses ------------------------------------------------------------------------------------------------------------
void hoverBass(TinyVPatch& p)   // the classic "hoover": detuned PWM stack that dives into each note
{
    S(p, P_VOICE_MODE, VM_MONO); S(p, P_UNISON, 6); S(p, P_UNI_DETUNE, 0.8f); S(p, P_UNI_SPREAD, 1.0f);
    S(p, P_GLIDE, 0.2f);
    S(p, P_OSC1_WAVE, OW_PULSE); S(p, P_OSC1_PWM_LFO, 0.3600f); S(p, P_OSC1_ENV_PITCH, 0.3325f);
    S(p, P_OSC2_WAVE, OW_SAW); S(p, P_OSC2_LEVEL, 0.7f); S(p, P_OSC2_OCT, -1); S(p, P_OSC2_ENV_PITCH, 0.3325f);
    S(p, P_ENV2_ATTACK, 0.0f); S(p, P_ENV2_DECAY, 0.5035f); S(p, P_ENV2_SUSTAIN, 0.0f);
    S(p, P_LFO2_RATE, 0.5145f);
    S(p, P_CUTOFF, 0.7f); S(p, P_RESONANCE, 0.1f); S(p, P_FILTER_ENV, 0.0f);
    S(p, P_MOD_MODE, MM_CHORUS); S(p, P_MOD_MIX, 0.4f); S(p, P_REVERB_MIX, 0.15f); S(p, P_VOLUME, 0.62f);
}
void acidSquelch(TinyVPatch& p)
{
    S(p, P_VOICE_MODE, VM_LEGATO); S(p, P_GLIDE, 0.22f); S(p, P_GLIDE_AUTO, 1);
    S(p, P_OSC1_WAVE, OW_SAW); S(p, P_OSC1_LEVEL, 0.9f);
    S(p, P_CUTOFF, 0.28f); S(p, P_RESONANCE, 0.82f); S(p, P_FILTER_ENV, 0.6910f); S(p, P_KEY_TRACK, 0.3f); S(p, P_FILTER_VEL, 0.6f);
    S(p, P_ENV2_ATTACK, 0.0f); S(p, P_ENV2_DECAY, 0.4862f); S(p, P_ENV2_SUSTAIN, 0.0f); S(p, P_ENV2_VEL, 0.4f);
    S(p, P_ENV1_DECAY, 0.5209f); S(p, P_ENV1_SUSTAIN, 0.7f); S(p, P_ENV1_RELEASE, 0.2604f); S(p, P_ENV1_TRIGGER, 0);
    S(p, P_DRIVE, 0.45f); S(p, P_DIST_AMOUNT, 0.15f); S(p, P_DELAY_MIX, 0.18f); S(p, P_DELAY_SYNC, 9);
    S(p, P_VOLUME, 0.65f);
}
void subPulseBass(TinyVPatch& p)
{
    S(p, P_VOICE_MODE, VM_MONO); S(p, P_OSC_RESET, 1);
    S(p, P_OSC1_WAVE, OW_PULSE); S(p, P_OSC1_PW, 0.4f); S(p, P_OSC1_OCT, -1);
    S(p, P_OSC2_WAVE, OW_SINE); S(p, P_OSC2_LEVEL, 0.7f); S(p, P_OSC2_OCT, -2);
    S(p, P_CUTOFF, 0.32f); S(p, P_RESONANCE, 0.2f); S(p, P_FILTER_ENV, 0.5944f);
    S(p, P_ENV2_ATTACK, 0.0f); S(p, P_ENV2_DECAY, 0.4775f); S(p, P_ENV2_SUSTAIN, 0.1f);
    S(p, P_ENV1_ATTACK, 0.0434f); S(p, P_ENV1_RELEASE, 0.3473f); S(p, P_VOLUME, 0.56f);
}
void reeseGrowl(TinyVPatch& p)
{
    S(p, P_VOICE_MODE, VM_MONO); S(p, P_GLIDE, 0.1f);
    S(p, P_OSC1_WAVE, OW_SAW); S(p, P_OSC1_OCT, -1); S(p, P_OSC1_CENTS, -14);
    S(p, P_OSC2_WAVE, OW_SAW); S(p, P_OSC2_LEVEL, 0.8f); S(p, P_OSC2_OCT, -1); S(p, P_OSC2_CENTS, 14);
    S(p, P_OSC3_WAVE, OW_SINE); S(p, P_OSC3_LEVEL, 0.5f); S(p, P_OSC3_OCT, -2);
    S(p, P_CUTOFF, 0.42f); S(p, P_RESONANCE, 0.3f); S(p, P_FILTER_ENV, 0.3915f); S(p, P_FILTER_LFO, 0.4579f);
    S(p, P_LFO2_SYNC, 10); S(p, P_LFO2_WAVE, LW_SINE);
    S(p, P_DRIVE, 0.5f); S(p, P_DIST_AMOUNT, 0.25f); S(p, P_DIST_TONE, 0.4f);
    S(p, P_MOD_MODE, MM_CHORUS); S(p, P_MOD_MIX, 0.25f); S(p, P_VOLUME, 0.73f);
}
void rubberMono(TinyVPatch& p)
{
    S(p, P_VOICE_MODE, VM_LEGATO); S(p, P_GLIDE, 0.16f); S(p, P_GLIDE_MODE, 1);
    S(p, P_OSC1_WAVE, OW_TRI); S(p, P_OSC1_LEVEL, 0.8f); S(p, P_OSC1_OCT, -1);
    S(p, P_OSC2_WAVE, OW_PULSE); S(p, P_OSC2_LEVEL, 0.45f); S(p, P_OSC2_OCT, -1); S(p, P_OSC2_PW, 0.15f);
    S(p, P_FILTER_SLOPE, 0); S(p, P_CUTOFF, 0.35f); S(p, P_RESONANCE, 0.55f); S(p, P_FILTER_ENV, 0.6316f);
    S(p, P_ENV2_ATTACK, 0.0f); S(p, P_ENV2_DECAY, 0.5209f); S(p, P_ENV2_SUSTAIN, 0.15f);
    S(p, P_ENV1_RELEASE, 0.3039f); S(p, P_VOLUME, 0.75f);
}
void hooverDive(TinyVPatch& p)
{
    hoverBass(p);
    S(p, P_VOICE_MODE, VM_POLY); S(p, P_UNISON, 4);
    S(p, P_OSC1_ENV_PITCH, 0.4217f); S(p, P_OSC2_ENV_PITCH, 0.4217f); S(p, P_ENV2_DECAY, 0.5383f);
    S(p, P_OSC2_OCT, 0); S(p, P_MOD_MIX, 0.55f); S(p, P_REVERB_MIX, 0.2005f); S(p, P_DIST_AMOUNT, 0.15f);
    S(p, P_VOLUME, 0.453f);
}
void dirtySawBass(TinyVPatch& p)
{
    S(p, P_VOICE_MODE, VM_MONO); S(p, P_UNISON, 3); S(p, P_UNI_DETUNE, 0.35f); S(p, P_UNI_SPREAD, 0.5f);
    S(p, P_OSC1_WAVE, OW_SAW); S(p, P_OSC1_OCT, -1);
    S(p, P_OSC2_WAVE, OW_PULSE); S(p, P_OSC2_LEVEL, 0.55f); S(p, P_OSC2_OCT, -1); S(p, P_OSC2_PW, 0.3f);
    S(p, P_CUTOFF, 0.4f); S(p, P_RESONANCE, 0.35f); S(p, P_FILTER_ENV, 0.6214f);
    S(p, P_ENV2_ATTACK, 0.0f); S(p, P_ENV2_DECAY, 0.4514f); S(p, P_ENV2_SUSTAIN, 0.2f);
    S(p, P_DRIVE, 0.7f); S(p, P_DIST_AMOUNT, 0.35f); S(p, P_DIST_TYPE, 1); S(p, P_DIST_TONE, 0.5f);
    S(p, P_EQ_LOW, 3.0f); S(p, P_VOLUME, 0.501f);
}
void deepSineSub(TinyVPatch& p)
{
    S(p, P_VOICE_MODE, VM_LEGATO); S(p, P_GLIDE, 0.1f); S(p, P_OSC_RESET, 1);
    S(p, P_OSC1_WAVE, OW_SINE); S(p, P_OSC1_LEVEL, 0.95f); S(p, P_OSC1_OCT, -1);
    S(p, P_OSC2_WAVE, OW_TRI); S(p, P_OSC2_LEVEL, 0.2f);
    S(p, P_CUTOFF, 0.6f); S(p, P_RESONANCE, 0.0f); S(p, P_FILTER_ENV, 0.3915f);
    S(p, P_ENV1_ATTACK, 0.0868f); S(p, P_ENV1_RELEASE, 0.3907f); S(p, P_DRIVE, 0.25f); S(p, P_VOLUME, 0.83f);
}

// ---- Plucks / Arps / FX ------------------------------------------------------------------------------------------------
void sixteenthPluck(TinyVPatch& p)
{
    supersaw(p, 2, 0.3f);
    S(p, P_CUTOFF, 0.35f); S(p, P_RESONANCE, 0.3f); S(p, P_FILTER_ENV, 0.6694f);
    S(p, P_ENV2_ATTACK, 0.0f); S(p, P_ENV2_DECAY, 0.4775f); S(p, P_ENV2_SUSTAIN, 0.0f);
    S(p, P_ENV1_ATTACK, 0.0f); S(p, P_ENV1_DECAY, 0.5209f); S(p, P_ENV1_SUSTAIN, 0.0f); S(p, P_ENV1_RELEASE, 0.4775f);
    S(p, P_DELAY_MIX, 0.3f); S(p, P_DELAY_SYNC, 9); S(p, P_DELAY_FEEDBACK, 0.45f);
    S(p, P_REVERB_MIX, 0.2005f); S(p, P_VOLUME, 0.881f);
}
void arpMachine(TinyVPatch& p)
{
    S(p, P_ARP_ON, 1); S(p, P_ARP_MODE, AM_UP); S(p, P_ARP_OCTAVES, 2); S(p, P_ARP_RATE, 3); S(p, P_ARP_GATE, 0.45f);
    S(p, P_OSC1_WAVE, OW_PULSE); S(p, P_OSC1_PW, 0.3f); S(p, P_OSC1_PWM_LFO, 0.1800f);
    S(p, P_OSC2_WAVE, OW_SAW); S(p, P_OSC2_LEVEL, 0.4f); S(p, P_OSC2_CENTS, 7);
    S(p, P_CUTOFF, 0.42f); S(p, P_RESONANCE, 0.35f); S(p, P_FILTER_ENV, 0.6463f);
    S(p, P_ENV2_ATTACK, 0.0f); S(p, P_ENV2_DECAY, 0.4341f); S(p, P_ENV2_SUSTAIN, 0.0f);
    S(p, P_ENV1_DECAY, 0.4775f); S(p, P_ENV1_SUSTAIN, 0.3f); S(p, P_ENV1_RELEASE, 0.3907f);
    S(p, P_DELAY_MIX, 0.3f); S(p, P_DELAY_SYNC, 9); S(p, P_REVERB_MIX, 0.1337f); S(p, P_VOLUME, 0.98f);
}
void tranceGateArp(TinyVPatch& p)
{
    supersaw(p, 3, 0.5f);
    S(p, P_ARP_ON, 1); S(p, P_ARP_MODE, AM_CHORD); S(p, P_ARP_RATE, 3); S(p, P_ARP_GATE, 0.55f); S(p, P_ARP_OCTAVES, 1);
    S(p, P_CUTOFF, 0.62f); S(p, P_FILTER_ENV, 0.4932f); S(p, P_ENV2_DECAY, 0.4341f);
    S(p, P_ENV1_ATTACK, 0.0434f); S(p, P_ENV1_DECAY, 0.4775f); S(p, P_ENV1_SUSTAIN, 0.6f); S(p, P_ENV1_RELEASE, 0.3473f);
    S(p, P_DELAY_MIX, 0.25f); S(p, P_DELAY_SYNC, 9); S(p, P_REVERB_MIX, 0.2339f); S(p, P_VOLUME, 0.559f);
}
void bellPluck(TinyVPatch& p)
{
    S(p, P_OSC1_WAVE, OW_SINE); S(p, P_OSC1_LEVEL, 0.7f);
    S(p, P_OSC2_WAVE, OW_SINE); S(p, P_OSC2_SEMI, 7); S(p, P_OSC2_OCT, 1);
    S(p, P_OSC3_WAVE, OW_SINE); S(p, P_OSC3_LEVEL, 0.5f); S(p, P_OSC3_OCT, 2);
    S(p, P_FM_AMOUNT, 0.1200f); S(p, P_FM_ENV, 0.1879f); S(p, P_FM_DECAY, 0.5383f); S(p, P_RING_LEVEL, 0.3f);
    S(p, P_ENV2_ATTACK, 0.0f); S(p, P_ENV2_DECAY, 0.5383f); S(p, P_ENV2_SUSTAIN, 0.0f);
    S(p, P_ENV1_ATTACK, 0.0f); S(p, P_ENV1_DECAY, 0.6772f); S(p, P_ENV1_SUSTAIN, 0.0f); S(p, P_ENV1_RELEASE, 0.6077f);
    S(p, P_CUTOFF, 0.85f); S(p, P_FILTER_ENV, 0.0f); S(p, P_RESONANCE, 0.0f);
    S(p, P_DELAY_MIX, 0.2f); S(p, P_DELAY_SYNC, 10); S(p, P_REVERB_MIX, 0.2673f); S(p, P_VOLUME, 0.62f);
}
void chordStab(TinyVPatch& p)
{
    supersaw(p, 2, 0.4f);
    S(p, P_OSC3_WAVE, OW_PULSE); S(p, P_OSC3_LEVEL, 0.4f); S(p, P_OSC3_OCT, 1);
    S(p, P_CUTOFF, 0.45f); S(p, P_RESONANCE, 0.2f); S(p, P_FILTER_ENV, 0.6316f);
    S(p, P_ENV2_ATTACK, 0.0f); S(p, P_ENV2_DECAY, 0.5035f); S(p, P_ENV2_SUSTAIN, 0.05f);
    S(p, P_ENV1_ATTACK, 0.0f); S(p, P_ENV1_DECAY, 0.5556f); S(p, P_ENV1_SUSTAIN, 0.0f); S(p, P_ENV1_RELEASE, 0.4341f);
    S(p, P_MOD_MODE, MM_CHORUS); S(p, P_MOD_MIX, 0.3f); S(p, P_REVERB_MIX, 0.3141f); S(p, P_REVERB_SIZE, 0.7f);
    S(p, P_VOLUME, 0.881f);
}
void delayPluck(TinyVPatch& p)
{
    S(p, P_OSC1_WAVE, OW_PULSE); S(p, P_OSC1_PW, 0.22f);
    S(p, P_OSC2_WAVE, OW_TRI); S(p, P_OSC2_LEVEL, 0.5f); S(p, P_OSC2_OCT, 1);
    S(p, P_CUTOFF, 0.5f); S(p, P_FILTER_ENV, 0.5944f); S(p, P_ENV2_ATTACK, 0.0f); S(p, P_ENV2_DECAY, 0.4341f); S(p, P_ENV2_SUSTAIN, 0.0f);
    S(p, P_ENV1_ATTACK, 0.0f); S(p, P_ENV1_DECAY, 0.5035f); S(p, P_ENV1_SUSTAIN, 0.0f); S(p, P_ENV1_RELEASE, 0.4341f);
    S(p, P_DELAY_MIX, 0.5f); S(p, P_DELAY_SYNC, 7); S(p, P_DELAY_FEEDBACK, 0.6f); S(p, P_DELAY_DAMP, 0.55f);
    S(p, P_REVERB_MIX, 0.1671f); S(p, P_VOLUME, 0.66f);
}
void ringBells(TinyVPatch& p)
{
    S(p, P_OSC1_WAVE, OW_TRI); S(p, P_OSC1_LEVEL, 0.3f);
    S(p, P_OSC2_WAVE, OW_SINE); S(p, P_OSC2_SEMI, 5); S(p, P_OSC2_OCT, 1); S(p, P_OSC2_CENTS, 12);
    S(p, P_RING_LEVEL, 0.85f);
    S(p, P_ENV1_ATTACK, 0.0f); S(p, P_ENV1_DECAY, 0.6945f); S(p, P_ENV1_SUSTAIN, 0.0f); S(p, P_ENV1_RELEASE, 0.6511f);
    S(p, P_CUTOFF, 0.8f); S(p, P_FILTER_ENV, 0.0f); S(p, P_RESONANCE, 0.1f);
    S(p, P_MOD_MODE, MM_PHASER); S(p, P_MOD_MIX, 0.3f); S(p, P_DELAY_MIX, 0.25f); S(p, P_DELAY_SYNC, 9);
    S(p, P_REVERB_MIX, 0.3575f); S(p, P_REVERB_SIZE, 0.85f); S(p, P_VOLUME, 0.91f);
}
void riserNoise(TinyVPatch& p)
{
    S(p, P_OSC1_LEVEL, 0.25f); S(p, P_OSC1_WAVE, OW_SAW); S(p, P_UNISON, 4); S(p, P_UNI_DETUNE, 0.9f);
    S(p, P_NOISE_LEVEL, 1.0f);
    S(p, P_CUTOFF, 0.25f); S(p, P_RESONANCE, 0.6f); S(p, P_FILTER_TYPE, FT_BP); S(p, P_FILTER_SLOPE, 0);
    S(p, P_FILTER_ENV, 0.7990f); S(p, P_ENV2_ATTACK, 0.7292f); S(p, P_ENV2_SUSTAIN, 1.0f); S(p, P_ENV2_DECAY, 0.8682f);
    S(p, P_OSC1_ENV_PITCH, 0.3000f);
    S(p, P_ENV1_ATTACK, 0.6077f); S(p, P_ENV1_RELEASE, 0.6511f);
    S(p, P_AUTOPAN_DEPTH, 0.6f); S(p, P_AUTOPAN_SYNC, 4);
    S(p, P_DELAY_MIX, 0.3f); S(p, P_DELAY_SYNC, 9); S(p, P_REVERB_MIX, 0.3793f); S(p, P_REVERB_SIZE, 0.9f);
    S(p, P_VOLUME, 0.824f);
}

const Def kDefs[kFactoryPresetCount] = {
    { "Neon Supersaw", "Lead", neonSupersaw },     { "Gatekeeper", "Lead", gatekeeperLead },
    { "Sync Screamer", "Lead", syncScreamer },     { "Hollow Square", "Lead", hollowSquare },
    { "Euphoric Lead", "Lead", euphoricLead },     { "Portamento Sine", "Lead", portamentoSine },
    { "FM Glass Lead", "Lead", fmGlassLead },      { "Detuned Anthem", "Lead", detunedAnthem },

    { "Supersaw Dawn", "Pad", supersawDawn },      { "Velvet Strings", "Pad", velvetStrings },
    { "Warm Analog Pad", "Pad", warmAnalogPad },   { "Phase Drift Pad", "Pad", phaseDriftPad },
    { "Glacier Choir", "Pad", glacierChoir },      { "PWM Ensemble", "Pad", pwmEnsemble },
    { "Sunset Sweep", "Pad", sunsetSweep },        { "Dark Matter Pad", "Pad", darkMatterPad },

    { "Hover Bass", "Bass", hoverBass },           { "Acid Squelch", "Bass", acidSquelch },
    { "Sub Pulse Bass", "Bass", subPulseBass },    { "Reese Growl", "Bass", reeseGrowl },
    { "Rubber Mono", "Bass", rubberMono },         { "Hoover Dive", "Bass", hooverDive },
    { "Dirty Saw Bass", "Bass", dirtySawBass },    { "Deep Sine Sub", "Bass", deepSineSub },

    { "16th Pluck", "Pluck/Arp", sixteenthPluck }, { "Arp Machine", "Pluck/Arp", arpMachine },
    { "Trance Gate Arp", "Pluck/Arp", tranceGateArp }, { "Bell Pluck", "Pluck/Arp", bellPluck },
    { "Chord Stab", "Pluck/Arp", chordStab },      { "Delay Pluck", "Pluck/Arp", delayPluck },
    { "Ring Bells", "Pluck/Arp", ringBells },      { "Riser Noise", "Pluck/Arp", riserNoise },
};

} // namespace

const char* factoryPresetName(int i) { return (i >= 0 && i < kFactoryPresetCount) ? kDefs[i].name : ""; }
const char* factoryPresetCategory(int i) { return (i >= 0 && i < kFactoryPresetCount) ? kDefs[i].category : ""; }

bool buildFactoryPreset(int i, TinyVPatch& out)
{
    if (i < 0 || i >= kFactoryPresetCount) return false;
    out.setDefaults();
    out.setName(kDefs[i].name);
    kDefs[i].build(out);
    return true;
}

} // namespace tinyv
