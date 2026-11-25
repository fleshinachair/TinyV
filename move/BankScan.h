// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV for Move - one-time scan of <module>/banks/ for .syx / .mid / .fxp / .fxb / .json banks.
// The ONLY file I/O in the module. Called from create_instance, which Schwung runs on its loader thread (SCHED_OTHER),
// never from render_block / set_param / get_param.
#pragma once

#include "../dsp/TinyVPatch.h"

namespace tinyv {
namespace move {

constexpr int kBankMaxPatches = 512;   // programs per bank

// Receives the programs of one file. `patches` is only valid during the call.
typedef void (*BankSink)(void* ctx, const char* bankName, const TinyVPatch* patches, int count);

// Reads every supported file in `dir`, in name order, and hands each to `sink` as its own bank (named after the file).
// Stops after maxBanks files. Returns the number of files that contributed programs.
int scanBankFolder(const char* dir, BankSink sink, void* ctx, int maxBanks);

} // namespace move
} // namespace tinyv
