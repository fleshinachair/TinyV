// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// Writes module.json (and optionally chain_params.json / ui_hierarchy.json) from the parameter table.
// Usage: gen_module_json <module.json> [chain_params.json ui_hierarchy.json]
#include <cstdio>

#include "../move/MoveMeta.h"

static char g_buf[1 << 17];

static int dump(const char* path, int len)
{
    if (len < 0) { std::fprintf(stderr, "buffer too small for %s\n", path); return 1; }
    FILE* f = std::fopen(path, "wb");
    if (!f) { std::fprintf(stderr, "cannot write %s\n", path); return 1; }
    std::fwrite(g_buf, 1, static_cast<size_t>(len), f);
    std::fclose(f);
    std::printf("%s: %d bytes\n", path, len);
    return 0;
}

int main(int argc, char** argv)
{
    if (argc < 2) { std::fprintf(stderr, "usage: %s module.json [chain_params.json ui_hierarchy.json]\n", argv[0]); return 2; }
    const int n = tinyv::move::moduleJson(g_buf, sizeof g_buf);
    if (n > 8192) { std::fprintf(stderr, "module.json is %d bytes: the Schwung loader caps it at 8192\n", n); return 1; }
    int rc = dump(argv[1], n);
    if (argc >= 4) {
        rc |= dump(argv[2], tinyv::move::chainParamsJson(g_buf, sizeof g_buf));
        rc |= dump(argv[3], tinyv::move::uiHierarchyJson(g_buf, sizeof g_buf));
    }
    return rc;
}
