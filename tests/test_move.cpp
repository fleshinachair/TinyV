// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV - Move/Schwung wrapper test through the real plugin entry points with a fake host.
#include "TestUtil.h"

#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <cstdio>

#include "../dsp/TinyVParams.h"
#include "../move/MoveMeta.h"
#include "../move/schwung_api.h"
#include "../presets/FactoryPresets.h"
#include "../presets/VStationImporter.h"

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

float fakeBpm() { return 128.0f; }

char g_out[1 << 17];
char g_val[1 << 17];

const char* get(plugin_api_v2_t* api, void* inst, const char* key)
{
    const int n = api->get_param(inst, key, g_out, sizeof g_out);
    if (n < 0) g_out[0] = 0;
    return g_out;
}

void writeFile(const char* path, const void* data, size_t len)
{
    FILE* f = std::fopen(path, "wb");
    if (f) { std::fwrite(data, 1, len, f); std::fclose(f); }
}

size_t base64(const uint8_t* in, size_t len, char* out)
{
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t o = 0;
    for (size_t i = 0; i < len; i += 3) {
        const uint32_t v = (uint32_t)in[i] << 16 | (i + 1 < len ? (uint32_t)in[i + 1] << 8 : 0) | (i + 2 < len ? in[i + 2] : 0);
        out[o++] = t[(v >> 18) & 63];
        out[o++] = t[(v >> 12) & 63];
        out[o++] = i + 1 < len ? t[(v >> 6) & 63] : '=';
        out[o++] = i + 2 < len ? t[v & 63] : '=';
    }
    out[o] = 0;
    return o;
}

size_t makeBank(uint8_t* buf, int count, uint8_t cutoffBase)
{
    size_t len = 0;
    for (int k = 0; k < count; ++k) {
        uint8_t block[128];
        for (int i = 0; i < 128; ++i) block[i] = 64;
        block[0] = 2 << 3;                      // poly
        block[5] = 2 | (2 << 2) | (2 << 4);     // saws
        block[6] = 1 | (1 << 2) | (1 << 4);     // octave 0
        block[37] = 110;
        block[46] = static_cast<uint8_t>(cutoffBase + k);
        block[64] = 100;
        block[125] = 100;
        len += (size_t)VStationImporter::encodeProgramDump(block, 1, (uint8_t)k, buf + len, 270);
    }
    return len;
}

} // namespace

int main()
{
    std::printf("TinyV Move wrapper test\n");

    // Fixture: <module>/banks/Fixture.syx with 4 programs, found by the create-time scan.
    MKDIR("build");
    MKDIR("build/move_fixture");
    MKDIR("build/move_fixture/banks");
    static uint8_t bank[1 << 16];
    const size_t blen = makeBank(bank, 4, 30);
    writeFile("build/move_fixture/banks/Fixture.syx", bank, blen);

    host_api_v1_t host;
    std::memset(&host, 0, sizeof host);
    host.api_version = 1;
    host.sample_rate = 44100;
    host.frames_per_block = 128;
    host.get_bpm = fakeBpm;
    plugin_api_v2_t* api = move_plugin_init_v2(&host);
    CHECK(api && api->api_version == MOVE_PLUGIN_API_VERSION_2);
    void* a = api->create_instance("build/move_fixture", "{}");
    CHECK(a != nullptr);

    std::printf("== metadata\n");
    {
        const int cp = api->get_param(a, "chain_params", g_out, sizeof g_out);
        CHECK(cp > 0 && cp < 65536);
        writeFile("build/chain_params.json", g_out, (size_t)cp);
        const int uh = api->get_param(a, "ui_hierarchy", g_out, sizeof g_out);
        CHECK(uh > 0);
        writeFile("build/ui_hierarchy.json", g_out, (size_t)uh);
        const int mj = move::moduleJson(g_out, sizeof g_out);
        CHECKF(mj > 0 && mj <= 8192, "module.json is %d bytes (8 KB cap)", mj);
        writeFile("build/module.json", g_out, (size_t)mj);
        std::printf("   chain_params %d B, ui_hierarchy %d B, module.json %d B\n", cp, uh, mj);

        int seen[P_COUNT] = {};
        for (int pg = 0; pg < move::kNumPages; ++pg)
            for (int k = 0; k < move::kKnobs; ++k)
                if (move::kPages[pg].knobs[k] >= 0) ++seen[move::kPages[pg].knobs[k]];
        for (int i = 0; i < P_COUNT; ++i) {
            if (kParams[i].flags & PF_NOT_IN_PATCH) continue;
            CHECKF(seen[i] == 1, "%s appears on %d pages (want exactly 1)", kParams[i].key, seen[i]);
        }
    }

    std::printf("== banks folder scan, programs\n");
    CHECK(std::strcmp(get(api, a, "bank_list"), "[{\"index\":0,\"label\":\"Factory (32)\"},{\"index\":1,\"label\":\"Fixture (4)\"}]") == 0);
    CHECK(std::strcmp(get(api, a, "preset_count"), "32") == 0);
    api->set_param(a, "preset", "5");
    char want[64];
    std::snprintf(want, sizeof want, "6 %s", factoryPresetName(5));
    CHECKF(std::strcmp(get(api, a, "preset_name"), want) == 0, "preset_name '%s'", g_out);
    api->set_param(a, "bank", "1");
    CHECK(std::strcmp(get(api, a, "preset_count"), "4") == 0);
    CHECKF(std::strcmp(get(api, a, "preset_name"), "1 Fixture 1-00") == 0, "imported name '%s'", g_out);
    CHECKF(std::fabs(std::atof(get(api, a, "cutoff")) - 30 / 127.0) < 1e-3, "cutoff %s", g_out);
    api->set_param(a, "bank", "0");

    std::printf("== parameters and state\n");
    api->set_param(a, "cutoff", "0.3");
    CHECK(std::strcmp(get(api, a, "cutoff"), "0.3000") == 0);
    api->set_param(a, "osc1_oct", "-1");
    CHECK(std::strcmp(get(api, a, "osc1_oct"), "-1") == 0);
    api->set_param(a, "filter_type", "2");
    CHECK(std::strcmp(get(api, a, "filter_type"), "2") == 0);
    api->set_param(a, "eq_low", "99");                     // clamped to the range
    CHECK(std::strcmp(get(api, a, "eq_low"), "12.0000") == 0);
    api->set_param(a, "patch_name", "My Edit");
    const int sl = api->get_param(a, "state", g_val, sizeof g_val);
    CHECK(sl > 0);
    void* b = api->create_instance("build/move_fixture", nullptr);
    CHECK(b != nullptr);
    api->set_param(b, "state", g_val);
    for (const char* k : { "cutoff", "osc1_oct", "filter_type", "eq_low", "preset", "bank" }) {
        char va[64];
        std::snprintf(va, sizeof va, "%s", get(api, a, k));
        CHECKF(std::strcmp(va, get(api, b, k)) == 0, "state round trip %s: %s vs %s", k, va, g_out);
    }
    CHECKF(std::strcmp(get(api, b, "preset_name"), "1 My Edit") == 0, "restored name '%s'", g_out);

    std::printf("== chunked import from the remote UI\n");
    {
        static uint8_t up[1 << 16];
        static char b64[1 << 17];
        const size_t ulen = makeBank(up, 3, 90);
        const size_t n64 = base64(up, ulen, b64);
        const size_t half = (n64 / 2) & ~(size_t)3;
        // chunk 0 and 1, each padded past 256 bytes with spaces (the decoder skips them)
        std::snprintf(g_val, sizeof g_val, "0/2/Upload Bank.syx|%.*s", (int)half, b64);
        api->set_param(a, "import", g_val);
        CHECK(std::strstr(get(api, a, "import_status"), "\"rev\":") != nullptr);
        std::snprintf(g_val, sizeof g_val, "1/2/Upload Bank.syx|%s%300s", b64 + half, "");
        long allocs;
        {
            AllocWindow win;
            api->set_param(a, "import", g_val);
            allocs = win.count();
        }
        CHECKF(allocs == 0, "%ld allocations during import", allocs);
        CHECKF(std::strstr(get(api, a, "import_status"), "\"ok\":true,\"count\":3") != nullptr, "status %s", g_out);
        CHECK(std::strcmp(get(api, a, "bank"), "1") == 0);
        CHECK(std::strcmp(get(api, a, "preset_count"), "3") == 0);
        CHECKF(std::strcmp(get(api, a, "bank_name"), "Upload Bank") == 0, "bank name '%s'", g_out);
        CHECKF(std::strstr(get(api, a, "bank_names"), "\"Upload Bank 1-02\"") != nullptr, "bank_names %s", g_out);
        CHECK(std::fabs(std::atof(get(api, a, "cutoff")) - 90 / 127.0) < 1e-3);

        // Out-of-order chunk is rejected, current bank survives
        std::snprintf(g_val, sizeof g_val, "1/2/x.syx|AAAA%300s", "");
        api->set_param(a, "import", g_val);
        CHECKF(std::strstr(get(api, a, "import_status"), "\"ok\":false") != nullptr, "status %s", g_out);
        CHECK(std::strcmp(get(api, a, "preset_count"), "3") == 0);
        // Garbage file
        std::snprintf(g_val, sizeof g_val, "0/1/junk.bin|SGVsbG8gd29ybGQ=%300s", "");
        api->set_param(a, "import", g_val);
        CHECKF(std::strstr(get(api, a, "import_status"), "\"ok\":false") != nullptr, "status %s", g_out);
        CHECK(std::strcmp(get(api, a, "preset_count"), "3") == 0);
    }

    std::printf("== audio, MIDI, tempo, voices\n");
    {
        static int16_t pcm[128 * 2];
        api->set_param(a, "bank", "0");
        api->set_param(a, "preset", "0");
        const uint8_t on1[3] = { 0x90, 60, 100 }, on2[3] = { 0x90, 64, 100 }, off1[3] = { 0x80, 60, 0 };
        const uint8_t bend[3] = { 0xE0, 0x00, 0x60 }, wheel[3] = { 0xB0, 1, 127 };
        long allocs;
        int peak = 0;
        {
            AllocWindow win;
            api->on_midi(a, on1, 3, 0);
            api->on_midi(a, on2, 3, 0);
            api->on_midi(a, bend, 3, 0);
            api->on_midi(a, wheel, 3, 0);
            for (int i = 0; i < 200; ++i) {
                api->render_block(a, pcm, 128);
                for (int s = 0; s < 256; ++s) peak = pcm[s] > peak ? pcm[s] : (-pcm[s] > peak ? -pcm[s] : peak);
                if (i == 100) api->on_midi(a, off1, 3, 0);
                char tmp[64];
                api->get_param(a, "voices", tmp, sizeof tmp);
                api->get_param(a, "preset_name", tmp, sizeof tmp);
                api->set_param(a, "cutoff", "0.5");
            }
            allocs = win.count();
        }
        CHECKF(allocs == 0, "%ld allocations in the audio path", allocs);
        CHECKF(peak > 1000, "audio peak %d", peak);
        CHECK(std::atoi(get(api, a, "voices")) != 0);
        CHECKF(std::strcmp(get(api, a, "tempo"), "128.0000") == 0, "tempo %s", g_out);
        api->set_param(a, "all_notes_off", "1");
    }

    api->destroy_instance(b);
    api->destroy_instance(a);
    return testSummary("test_move");
}
