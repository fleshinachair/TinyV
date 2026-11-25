// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV for Move - page layout and host metadata JSON.
#include "MoveMeta.h"

#include <cstdarg>
#include <cstdio>

#include "../dsp/TinyVParams.h"

namespace tinyv {
namespace move {

// Row 1 = knobs 1-4, row 2 = knobs 5-8. Viz groups (filter, envelopes) must sit contiguously on one row.
const Page kPages[kNumPages] = {
    { "Main/Filter", { P_CUTOFF, P_RESONANCE, P_FILTER_TYPE, P_FILTER_SLOPE, P_FILTER_ENV, P_KEY_TRACK, P_DRIVE, P_VOLUME } },
    { "Oscillators", { P_OSC1_WAVE, P_OSC2_WAVE, P_OSC3_WAVE, P_SYNC, P_OSC2_SEMI, P_OSC2_CENTS, P_OSC3_SEMI, P_FM_AMOUNT } },
    { "Envelopes", { P_ENV1_ATTACK, P_ENV1_DECAY, P_ENV1_SUSTAIN, P_ENV1_RELEASE, P_ENV2_ATTACK, P_ENV2_DECAY, P_ENV2_SUSTAIN, P_ENV2_RELEASE } },
    { "LFOs", { P_LFO1_WAVE, P_LFO1_RATE, P_LFO1_SYNC, P_LFO1_DELAY, P_LFO2_WAVE, P_LFO2_RATE, P_FILTER_LFO, P_OSC1_PWM_LFO } },
    { "FX", { P_DIST_AMOUNT, P_MOD_MODE, P_MOD_MIX, P_DELAY_MIX, P_DELAY_SYNC, P_DELAY_FEEDBACK, P_REVERB_MIX, P_REVERB_SIZE } },
    { "Arp/Unison", { P_ARP_ON, P_ARP_MODE, P_ARP_OCTAVES, P_ARP_RATE, P_ARP_GATE, P_UNISON, P_UNI_DETUNE, P_VOICE_MODE } },

    { "Mixer", { P_OSC1_LEVEL, P_OSC2_LEVEL, P_OSC3_LEVEL, P_NOISE_LEVEL, P_RING_LEVEL, P_NOISE_TYPE, P_FM_ENV, P_GLIDE } },
    { "Osc 1", { P_OSC1_OCT, P_OSC1_SEMI, P_OSC1_CENTS, P_OSC1_PW, P_OSC1_PWM_ENV, P_OSC1_LFO_PITCH, P_OSC1_ENV_PITCH, P_RAND_DETUNE } },
    { "Osc 2", { P_OSC2_OCT, P_OSC2_PW, P_OSC2_PWM_LFO, P_OSC2_PWM_ENV, P_OSC2_LFO_PITCH, P_OSC2_ENV_PITCH, P_FM_ATTACK, P_FM_DECAY } },
    { "Osc 3", { P_OSC3_OCT, P_OSC3_CENTS, P_OSC3_PW, P_OSC3_PWM_LFO, P_OSC3_PWM_ENV, P_OSC3_LFO_PITCH, P_OSC3_ENV_PITCH, P_FM_VEL } },
    { "Voice", { P_UNI_SPREAD, P_GLIDE_MODE, P_GLIDE_AUTO, P_DRIFT, P_BEND_RANGE, P_OSC_RESET, P_WHEEL_VIB, P_WHEEL_CUTOFF } },
    { "Mod/Vel", { P_FILTER_VEL, P_ENV1_VEL, P_ENV2_VEL, P_ENV1_TRIGGER, P_ENV2_TRIGGER, P_LFO1_KEYSYNC, P_LFO2_KEYSYNC, P_LFO2_SYNC } },
    { "FX Detail", { P_DIST_TYPE, P_DIST_TONE, P_EQ_LOW, P_EQ_HIGH, P_MOD_RATE, P_MOD_DEPTH, P_MOD_FEEDBACK, P_DELAY_TIME } },
    { "Space/Pan", { P_DELAY_PINGPONG, P_DELAY_DAMP, P_REVERB_DAMP, P_PAN, P_AUTOPAN_DEPTH, P_AUTOPAN_RATE, P_AUTOPAN_SYNC, P_LFO2_DELAY } },
    { "FX More", { P_DELAY_RATIO, P_DELAY_WIDTH, -1, -1, -1, -1, -1, -1 } },
};

namespace {

struct Jw {
    char* buf;
    int cap, len = 0;
    bool bad = false;
    Jw(char* b, int c) : buf(b), cap(c) { if (cap > 0) buf[0] = 0; else bad = true; }
    void put(const char* fmt, ...)
    {
        if (bad) return;
        va_list ap;
        va_start(ap, fmt);
        const int n = std::vsnprintf(buf + len, static_cast<size_t>(cap - len), fmt, ap);
        va_end(ap);
        if (n < 0 || n >= cap - len) { bad = true; return; }
        len += n;
    }
    int finish() const { return bad ? -1 : len; }
};

const char* vizFor(int id)
{
    switch (id) {
    case P_CUTOFF: return "{\"group\":\"filter\",\"role\":\"cutoff\"}";
    case P_RESONANCE: return "{\"group\":\"filter\",\"role\":\"resonance\"}";
    case P_FILTER_TYPE: return "{\"group\":\"filter\",\"role\":\"mode\"}";
    case P_FILTER_SLOPE: return "{\"group\":\"filter\",\"role\":\"slope\"}";
    case P_ENV1_ATTACK: return "{\"group\":\"amp\",\"role\":\"attack\"}";
    case P_ENV1_DECAY: return "{\"group\":\"amp\",\"role\":\"decay\"}";
    case P_ENV1_SUSTAIN: return "{\"group\":\"amp\",\"role\":\"sustain\"}";
    case P_ENV1_RELEASE: return "{\"group\":\"amp\",\"role\":\"release\"}";
    case P_ENV2_ATTACK: return "{\"group\":\"mod\",\"role\":\"attack\"}";
    case P_ENV2_DECAY: return "{\"group\":\"mod\",\"role\":\"decay\"}";
    case P_ENV2_SUSTAIN: return "{\"group\":\"mod\",\"role\":\"sustain\"}";
    case P_ENV2_RELEASE: return "{\"group\":\"mod\",\"role\":\"release\"}";
    case P_OSC1_WAVE: case P_OSC2_WAVE: case P_OSC3_WAVE: return "{\"kind\":\"waveform\"}";
    case P_BEND_RANGE: return "{\"extra_keys\":[\"export_data\"]}";   // volume already names four; a component may name 16 in all
    case P_VOLUME: return "{\"kind\":\"fader\",\"extra_keys\":[\"voices\",\"preset_name\",\"import_status\",\"bank_names\"]}";
    default: return nullptr;
    }
}

// key, name, type, range, default, options (no braces)
void putMeta(Jw& w, int id)
{
    const ParamInfo& p = kParams[id];
    w.put("\"key\":\"%s\",\"name\":\"%s\",", p.key, p.name);
    if (p.type == ParamType::Enum || p.type == ParamType::Bool) {
        w.put("\"type\":\"enum\",\"options\":[");
        const int n = enumOptionCount(id);
        for (int i = 0; i < n; ++i) {
            char o[24];
            enumOptionName(id, i, o, sizeof o);
            w.put("%s\"%s\"", i ? "," : "", o);
        }
        w.put("],\"default\":%d", static_cast<int>(p.def - p.min));
    } else if (p.type == ParamType::Int) {
        w.put("\"type\":\"int\",\"min\":%d,\"max\":%d,\"default\":%d", static_cast<int>(p.min), static_cast<int>(p.max), static_cast<int>(p.def));
    } else {
        w.put("\"type\":\"float\",\"min\":%g,\"max\":%g,\"default\":%g", static_cast<double>(p.min), static_cast<double>(p.max), static_cast<double>(p.def));
        if (p.unit && p.unit[0]) w.put(",\"unit\":\"%s\"", p.unit);
    }
    if (const char* v = vizFor(id)) w.put(",\"viz\":%s", v);
}

void putHierarchy(Jw& w)
{
    w.put("{\"levels\":{\"root\":{\"name\":\"%s\",\"label\":\"%s\",\"list_param\":\"preset\",\"count_param\":\"preset_count\","
          "\"name_param\":\"preset_name\",\"params\":[", kModuleName, kModuleName);
    for (int pg = 0; pg < kNumPages; ++pg) w.put("%s{\"level\":\"p%d\",\"label\":\"%s\"}", pg ? "," : "", pg + 1, kPages[pg].name);
    w.put(",{\"level\":\"bank_list\",\"label\":\"Select Bank\"}],\"knobs\":[]}");
    for (int pg = 0; pg < kNumPages; ++pg) {
        w.put(",\"p%d\":{\"name\":\"%s\",\"params\":[", pg + 1, kPages[pg].name);
        bool first = true;
        for (int k = 0; k < kKnobs; ++k) {
            const int id = kPages[pg].knobs[k];
            if (id < 0) continue;
            w.put("%s{\"key\":\"%s\",\"label\":\"%s\"}", first ? "" : ",", kParams[id].key, kParams[id].label);
            first = false;
        }
        w.put("],\"knobs\":[");
        for (int k = 0; k < kKnobs; ++k) {
            const int id = kPages[pg].knobs[k];
            w.put("%s\"%s\"", k ? "," : "", id >= 0 ? kParams[id].key : "");
        }
        w.put("]}");
    }
    w.put(",\"bank_list\":{\"name\":\"Select Bank\",\"label\":\"Select Bank\",\"items_param\":\"bank_list\","
          "\"select_param\":\"bank\",\"navigate_to\":\"root\"}}}");
}

} // namespace

int chainParamsJson(char* buf, int cap)
{
    Jw w(buf, cap);
    w.put("[");
    bool first = true;
    for (int i = 0; i < P_COUNT; ++i) {
        if (kParams[i].flags & PF_NOT_IN_PATCH) continue;   // tempo comes from the host clock
        w.put("%s{", first ? "" : ",");
        putMeta(w, i);
        w.put("}");
        first = false;
    }
    // Program selection (the root preset browser and the Select Bank level write these)
    w.put(",{\"key\":\"preset\",\"name\":\"Program\",\"type\":\"int\",\"min\":0,\"max\":511,\"default\":0}");
    w.put(",{\"key\":\"bank\",\"name\":\"Bank\",\"type\":\"int\",\"min\":0,\"max\":8,\"default\":0}");
    w.put("]");
    return w.finish();
}

int uiHierarchyJson(char* buf, int cap)
{
    Jw w(buf, cap);
    putHierarchy(w);
    return w.finish();
}

int moduleJson(char* buf, int cap)
{
    Jw w(buf, cap);
    w.put("{\"id\":\"%s\",\"name\":\"%s\",\"abbrev\":\"TinyV\",\"version\":\"%s\",\"api_version\":2,\"category\":\"instrument\","
          "\"author\":\"TinyV\",\"description\":\"8-voice virtual analog: 3 PolyBLEP oscillators, sync/FM/ring, ZDF multimode "
          "filter, unison, arpeggiator, 6-stage FX, K-Station/V-Station SysEx import, 32 original programs\","
          "\"dsp\":\"dsp.so\",\"ui\":\"ui.js\",\"capabilities\":{\"audio_out\":true,\"midi_in\":true,\"chainable\":true,"
          "\"component_type\":\"sound_generator\",\"ui_hierarchy\":", kModuleId, kModuleName, kVersion);
    putHierarchy(w);
    w.put("}}");
    return w.finish();
}

} // namespace move
} // namespace tinyv
