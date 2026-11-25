// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV for Move - one-time scan of <module>/banks/ for .syx / .mid / .fxp / .fxb / .json banks.
// The ONLY file I/O in the module. Called from create_instance, which Schwung runs on its loader thread (SCHED_OTHER),
// never from render_block / set_param / get_param.
#pragma once

#include "../dsp/TinyVPatch.h"

namespace tinyv {
namespace move {

// Appends every patch found to `out` (starting at *count, up to maxOut). bankName receives a display name.
// Returns the number of files that contributed patches.
int scanBankFolder(const char* dir, TinyVPatch* out, int maxOut, int* count, char* bankName, int bankNameCap);

} // namespace move
} // namespace tinyv
