// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV for Ableton Move (Schwung) - encoder pages and the JSON the host reads: chain_params, ui_hierarchy, module.json.
// Generated from dsp/TinyVParams.h so the host UI, the remote UI and the engine can never disagree about a parameter.
#pragma once

#include <cstdint>

namespace tinyv {
namespace move {

constexpr const char* kModuleId = "tinyv";
constexpr const char* kModuleName = "TinyV";
constexpr const char* kVersion = "0.1.0";

constexpr int kKnobs = 8;
constexpr int kMainPages = 6;    // Main/Filter, Oscillators, Envelopes, LFOs, FX, Arp/Unison
constexpr int kNumPages = 15;    // + detail pages so every patch parameter is reachable from the device

struct Page {
    const char* name;
    int16_t knobs[kKnobs];       // parameter ids, -1 = empty
};
extern const Page kPages[kNumPages];

// Keys pushed to the remote UI by the host's 500 ms heartbeat (declared via viz.extra_keys, max 4).
constexpr const char* kExtraKeys[4] = { "voices", "preset_name", "import_status", "bank_names" };

// All return the length written (excluding NUL) or -1 when `cap` is too small.
int chainParamsJson(char* buf, int cap);
int uiHierarchyJson(char* buf, int cap);
int moduleJson(char* buf, int cap);   // compact: the standalone loader caps module.json at 8 KB

} // namespace move
} // namespace tinyv
