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

} // namespace

int scanBankFolder(const char* dir, TinyVPatch* out, int maxOut, int* count, char* bankName, int bankNameCap)
{
    if (!dir || !out || !count) return 0;
    DIR* d = opendir(dir);
    if (!d) return 0;
    int files = 0;
    char firstName[64] = { 0 };
    while (struct dirent* e = readdir(d)) {
        if (e->d_name[0] == '.' || !supported(e->d_name) || *count >= maxOut) continue;
        char path[768];
        if (std::snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >= static_cast<int>(sizeof path)) continue;
        FILE* f = std::fopen(path, "rb");
        if (!f) continue;
        const size_t n = std::fread(g_fileBuf, 1, kMaxFile, f);
        std::fclose(f);
        char hint[64];
        std::snprintf(hint, sizeof hint, "%s", e->d_name);
        if (char* dot = std::strrchr(hint, '.')) *dot = 0;
        const ImportResult r = VStationImporter::importAny(g_fileBuf, n, out + *count, maxOut - *count, hint);
        if (r.count > 0) {
            if (!files) std::snprintf(firstName, sizeof firstName, "%s", hint);
            *count += r.count;
            ++files;
        }
    }
    closedir(d);
    if (bankName && bankNameCap > 0) std::snprintf(bankName, static_cast<size_t>(bankNameCap), "%s", files == 1 ? firstName : "Banks Folder");
    return files;
}

} // namespace move
} // namespace tinyv
