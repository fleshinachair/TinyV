// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV for Move - banks folder scan (see BankScan.h).
#include "BankScan.h"

#include <dirent.h>
#include <cstdio>
#include <cstring>
#include <strings.h>

#include "../presets/VStationImporter.h"

namespace tinyv {
namespace move {

namespace {

constexpr size_t kMaxFile = 1 << 20;   // 1 MB per bank file
uint8_t g_fileBuf[kMaxFile];

bool supported(const char* name)
{
    const char* dot = std::strrchr(name, '.');
    if (!dot) return false;
    return strcasecmp(dot, ".syx") == 0 || strcasecmp(dot, ".mid") == 0 || strcasecmp(dot, ".midi") == 0 ||
           strcasecmp(dot, ".fxp") == 0 || strcasecmp(dot, ".fxb") == 0 || strcasecmp(dot, ".json") == 0;
}

constexpr int kMaxNames = 64;
char g_names[kMaxNames][64];
TinyVPatch g_scratch[kBankMaxPatches];

} // namespace

int scanBankFolder(const char* dir, BankSink sink, void* ctx, int maxBanks)
{
    if (!dir || !sink) return 0;
    DIR* d = opendir(dir);
    if (!d) return 0;
    int n = 0;
    while (struct dirent* e = readdir(d)) {
        if (e->d_name[0] == '.' || !supported(e->d_name) || n >= kMaxNames || std::strlen(e->d_name) >= sizeof g_names[0]) continue;
        int i = n++;
        std::snprintf(g_names[i], sizeof g_names[i], "%s", e->d_name);
        for (; i > 0 && std::strcmp(g_names[i - 1], g_names[i]) > 0; --i) {   // insertion sort: stable bank order
            char t[64];
            std::memcpy(t, g_names[i], sizeof t);
            std::memcpy(g_names[i], g_names[i - 1], sizeof t);
            std::memcpy(g_names[i - 1], t, sizeof t);
        }
    }
    closedir(d);
    int banks = 0;
    for (int i = 0; i < n && banks < maxBanks; ++i) {
        char path[768];
        if (std::snprintf(path, sizeof path, "%s/%s", dir, g_names[i]) >= static_cast<int>(sizeof path)) continue;
        FILE* f = std::fopen(path, "rb");
        if (!f) continue;
        const size_t len = std::fread(g_fileBuf, 1, kMaxFile, f);
        std::fclose(f);
        char hint[64];
        std::snprintf(hint, sizeof hint, "%s", g_names[i]);
        if (char* dot = std::strrchr(hint, '.')) *dot = 0;
        const ImportResult r = VStationImporter::importAny(g_fileBuf, len, g_scratch, kBankMaxPatches, hint);
        if (r.count > 0) {
            sink(ctx, hint, g_scratch, r.count);
            ++banks;
        }
    }
    return banks;
}

} // namespace move
} // namespace tinyv
