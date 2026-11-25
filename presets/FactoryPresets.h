// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV - 32 original factory presets (4 groups of 8). Built on demand from the defaults: no static constructors,
// no allocation, so a wrapper can call buildFactoryPreset() from any thread.
#pragma once

#include "../dsp/TinyVPatch.h"

namespace tinyv {

constexpr int kFactoryPresetCount = 32;

const char* factoryPresetName(int index);
const char* factoryPresetCategory(int index);   // "Lead", "Pad", "Bass", "Pluck/Arp"
bool buildFactoryPreset(int index, TinyVPatch& out);

} // namespace tinyv
