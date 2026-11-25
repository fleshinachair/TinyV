// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV - JSON (de)serialization of patches and banks. Allocation-free: writes into caller buffers, parses in place.
//
// Patch:  {"format":"tinyv-patch","version":1,"name":"Neon Lead","params":{"volume":0.7,"osc1_wave":2,...}}
// Bank:   {"format":"tinyv-bank","version":1,"name":"My Bank","patches":[ <patch>, ... ]}
// The parser also accepts a bare array of patches, parameter values given as enum option names ("osc1_wave":"Saw"),
// and ignores unknown keys; parameters missing from a patch keep their defaults. Values are plain units (TinyVParams.h).
#pragma once

#include <cstddef>

#include "../dsp/TinyVPatch.h"

namespace tinyv {

// Returns the number of characters written (excluding the NUL) or -1 if `cap` is too small.
int writePatchJson(const TinyVPatch& patch, char* buf, int cap);
int writeBankJson(const TinyVPatch* patches, int count, const char* bankName, char* buf, int cap);

// Parses a patch, a bank or an array of patches. Returns the number of patches stored in `out` (<= maxOut), or -1 on a
// syntax error / when no patch was found. `bankName` (optional, >= 33 bytes) receives the bank name if present.
int parsePatchesJson(const char* text, size_t len, TinyVPatch* out, int maxOut, char* bankName = nullptr);

} // namespace tinyv
