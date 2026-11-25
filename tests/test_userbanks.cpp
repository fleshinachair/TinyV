// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV - the two bank folders: <module>/banks/ and the user folder (TINYV_USER_BANKS here, normally
// /data/UserData/schwung/tinyv_banks). A user file with the same bank name replaces the module's bank; the rest are added.
// Runs in its own process because the plugin scans the folders once per process.
#include "TestUtil.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "../dsp/TinyVParams.h"
#include "../move/schwung_api.h"
#include "../presets/PatchJson.h"

#if defined(_WIN32)
#include <direct.h>
#define MKDIR(p) _mkdir(p)
#else
#include <sys/stat.h>
#define MKDIR(p) mkdir(p, 0755)
#endif

extern "C" plugin_api_v2_t* move_plugin_init_v2(const host_api_v1_t* host);

using namespace tinyv;

namespace {

char g_out[1 << 16];

const char* get(plugin_api_v2_t* api, void* inst, const char* key)
{
    const int n = api->get_param(inst, key, g_out, sizeof g_out);
    if (n < 0) g_out[0] = 0;
    return g_out;
}

// Writes a bank file with `count` programs named "<prefix> <i>" and a given cutoff.
void writeBank(const char* path, const char* prefix, int count, float cutoff)
{
    static TinyVPatch p[8];
    static char text[1 << 16];
    for (int i = 0; i < count; ++i) {
        p[i].setDefaults();
        std::snprintf(p[i].name, sizeof p[i].name, "%s %d", prefix, i + 1);
        p[i].values[P_CUTOFF] = cutoff;
    }
    const int n = writeBankJson(p, count, "ignored", text, sizeof text);
    FILE* f = std::fopen(path, "wb");
    if (f && n > 0) std::fwrite(text, 1, static_cast<size_t>(n), f);
    if (f) std::fclose(f);
}

} // namespace

int main()
{
    std::printf("TinyV user bank folder test\n");
    MKDIR("build");
    MKDIR("build/ub_module");
    MKDIR("build/ub_module/banks");
    MKDIR("build/ub_user");
    writeBank("build/ub_module/banks/Shared.json", "Module", 3, 0.2f);
    writeBank("build/ub_module/banks/Mod Only.json", "Only", 1, 0.3f);
    writeBank("build/ub_user/Shared.json", "User", 2, 0.9f);
    writeBank("build/ub_user/Mine.json", "Mine", 1, 0.5f);
#if defined(_WIN32)
    _putenv_s("TINYV_USER_BANKS", "build/ub_user");
#else
    setenv("TINYV_USER_BANKS", "build/ub_user", 1);
#endif

    host_api_v1_t host;
    std::memset(&host, 0, sizeof host);
    host.api_version = 1;
    host.sample_rate = 44100;
    host.frames_per_block = 128;
    plugin_api_v2_t* api = move_plugin_init_v2(&host);
    CHECK(api != nullptr);
    void* a = api->create_instance("build/ub_module", "{}");
    CHECK(a != nullptr);

    // module folder first (Mod Only, Shared), then the user folder: Shared is replaced in place, Mine is new
    CHECKF(std::strstr(get(api, a, "bank_names"), "\"banks\":[{\"name\":\"Factory\",\"count\":32},{\"name\":\"Mod Only\",\"count\":1},{\"name\":\"Shared\",\"count\":2},{\"name\":\"Mine\",\"count\":1}]") != nullptr,
           "banks %s", g_out);
    api->set_param(a, "bank", "2");
    CHECKF(std::strcmp(get(api, a, "preset_name"), "1 User 1") == 0, "shared bank holds the user copy: '%s'", g_out);
    CHECK(std::strcmp(get(api, a, "cutoff"), "0.9000") == 0);
    api->set_param(a, "bank", "3");
    CHECKF(std::strcmp(get(api, a, "preset_name"), "1 Mine 1") == 0, "'%s'", g_out);
    api->set_param(a, "bank", "1");
    CHECKF(std::strcmp(get(api, a, "preset_name"), "1 Only 1") == 0, "'%s'", g_out);

    api->destroy_instance(a);
    return testSummary("test_userbanks");
}
