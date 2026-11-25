// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV - a complete sound program: name + every patch parameter in plain units (see TinyVParams.h).
#pragma once

#include "TinyVParams.h"

namespace tinyv {

constexpr int kPatchNameLen = 16;   // V-Station style 16-character names

struct TinyVPatch {
    char name[kPatchNameLen + 1];
    float values[P_COUNT];          // plain units; P_TEMPO (PF_NOT_IN_PATCH) is ignored on load

    void setDefaults()
    {
        std::memset(name, 0, sizeof name);
        std::memcpy(name, "Init", 4);
        for (int i = 0; i < P_COUNT; ++i) values[i] = kParams[i].def;
    }

    // Copies up to 16 printable ASCII characters (others become spaces), trims trailing spaces.
    void setName(const char* s, size_t maxLen = kPatchNameLen)
    {
        std::memset(name, 0, sizeof name);
        size_t n = 0;
        if (s) {
            for (; n < maxLen && n < static_cast<size_t>(kPatchNameLen) && s[n]; ++n) {
                const unsigned char c = static_cast<unsigned char>(s[n]);
                name[n] = (c >= 32 && c < 127) ? static_cast<char>(c) : ' ';
            }
        }
        while (n > 0 && name[n - 1] == ' ') name[--n] = 0;
        if (n == 0) std::memcpy(name, "Untitled", 8);
    }

    void set(int id, float plain) { if (id >= 0 && id < P_COUNT) values[id] = clampPlain(id, plain); }
    float get(int id) const { return (id >= 0 && id < P_COUNT) ? values[id] : 0.0f; }
};

inline TinyVPatch makeDefaultPatch()
{
    TinyVPatch p;
    p.setDefaults();
    return p;
}

} // namespace tinyv
