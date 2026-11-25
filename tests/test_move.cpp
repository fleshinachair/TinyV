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
#include "../presets/KStationMaps.h"
#include "../presets/PatchJson.h"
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
char g_want[64];
char* want_name() { return g_want; }
char g_val[1 << 17];

const char* get(plugin_api_v2_t* api, void* inst, const char* key)
{
    const int n = api->get_param(inst, key, g_out, sizeof g_out);
    if (n < 0) g_out[0] = 0;
    return g_out;
}

// Cutoff an imported K-Station knob value v should produce, given the current patch's filter slope.
double ksCutoff(plugin_api_v2_t* api, void* inst, int v)
{
    const int slope24 = std::atoi(get(api, inst, "filter_slope"));
    return slope24 ? tinyv::kKsCutoff24[v] : tinyv::kKsCutoff12[v];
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
    CHECKF(std::fabs(std::atof(get(api, a, "cutoff")) - ksCutoff(api, a, 30)) < 1e-3, "cutoff %s", g_out);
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
        std::snprintf(g_val, sizeof g_val, "0/2/0/Upload Bank.syx|%.*s", (int)half, b64);
        api->set_param(a, "import", g_val);
        CHECK(std::strstr(get(api, a, "import_status"), "\"rev\":") != nullptr);
        std::snprintf(g_val, sizeof g_val, "1/2/0/Upload Bank.syx|%s%300s", b64 + half, "");
        long allocs;
        {
            AllocWindow win;
            api->set_param(a, "import", g_val);
            allocs = win.count();
        }
        CHECKF(allocs == 0, "%ld allocations during import", allocs);
        CHECKF(std::strstr(get(api, a, "import_status"), "\"ok\":true,\"count\":3") != nullptr, "status %s", g_out);
        // target 0: a NEW bank named after the file, alongside the Fixture bank from the banks/ folder
        CHECK(std::strcmp(get(api, a, "bank"), "2") == 0);
        CHECK(std::strcmp(get(api, a, "preset"), "0") == 0);
        CHECK(std::strcmp(get(api, a, "preset_count"), "3") == 0);
        CHECKF(std::strcmp(get(api, a, "bank_name"), "Upload Bank") == 0, "bank name '%s'", g_out);
        CHECKF(std::strstr(get(api, a, "bank_names"), "\"banks\":[{\"name\":\"Factory\",\"count\":32},{\"name\":\"Fixture\",\"count\":4},{\"name\":\"Upload Bank\",\"count\":3}]") != nullptr, "bank_names %s", g_out);
        CHECKF(std::strstr(get(api, a, "bank_names"), "\"Upload Bank 1-02\"") != nullptr, "bank_names %s", g_out);
        CHECK(std::fabs(std::atof(get(api, a, "cutoff")) - ksCutoff(api, a, 90)) < 1e-3);

        // Out-of-order chunk is rejected, current bank survives
        std::snprintf(g_val, sizeof g_val, "1/2/0/x.syx|AAAA%300s", "");
        api->set_param(a, "import", g_val);
        CHECKF(std::strstr(get(api, a, "import_status"), "\"ok\":false") != nullptr, "status %s", g_out);
        CHECK(std::strcmp(get(api, a, "preset_count"), "3") == 0);
        // Garbage file
        std::snprintf(g_val, sizeof g_val, "0/1/0/junk.bin|SGVsbG8gd29ybGQ=%300s", "");
        api->set_param(a, "import", g_val);
        CHECKF(std::strstr(get(api, a, "import_status"), "\"ok\":false") != nullptr, "status %s", g_out);
        CHECK(std::strcmp(get(api, a, "preset_count"), "3") == 0);
        CHECKF(std::strstr(get(api, a, "bank_list"), "\"index\":3") == nullptr, "no extra bank from a failed import: %s", g_out);

        // target 1: ADD to the existing Fixture bank; its first new program is loaded
        static uint8_t up2[1 << 12];
        static char b642[1 << 13];
        const size_t n642 = base64(up2, makeBank(up2, 2, 50), b642);
        CHECK(n642 > 0);
        std::snprintf(g_val, sizeof g_val, "0/1/1/Extra.syx|%s%300s", b642, "");
        api->set_param(a, "import", g_val);
        CHECKF(std::strstr(get(api, a, "import_status"), "\"ok\":true,\"count\":2") != nullptr, "status %s", g_out);
        CHECK(std::strcmp(get(api, a, "bank"), "1") == 0);
        CHECK(std::strcmp(get(api, a, "preset"), "4") == 0);
        CHECK(std::strcmp(get(api, a, "preset_count"), "6") == 0);
        CHECK(std::fabs(std::atof(get(api, a, "cutoff")) - ksCutoff(api, a, 50)) < 1e-3);
        // a target that does not exist is refused
        std::snprintf(g_val, sizeof g_val, "0/1/7/Extra.syx|%s%300s", b642, "");
        api->set_param(a, "import", g_val);
        CHECKF(std::strstr(get(api, a, "import_status"), "No such bank") != nullptr, "status %s", g_out);
    }

    std::printf("== bank management\n");
    {
        void* c = api->create_instance("build/move_fixture", nullptr);   // a second instance sharing the banks
        api->set_param(a, "bank", "1");
        api->set_param(c, "bank", "1");
        api->set_param(a, "preset", "2");
        api->set_param(c, "preset", "5");
        api->set_param(a, "program_rename", "2|My Lead 1");
        CHECKF(std::strcmp(get(api, a, "preset_name"), "3 My Lead 1") == 0, "renamed '%s'", g_out);
        CHECKF(std::strstr(get(api, a, "bank_names"), "\"My Lead 1\"") != nullptr, "bank_names %s", g_out);
        api->set_param(a, "program_rename", "99|x");
        CHECKF(std::strstr(get(api, a, "import_status"), "\"ok\":false") != nullptr, "status %s", g_out);

        long allocs;
        {
            AllocWindow win;
            api->set_param(a, "program_delete", "0|1");                    // first program of the Fixture bank
            allocs = win.count();
        }
        CHECKF(allocs == 0, "%ld allocations during delete", allocs);
        CHECK(std::strcmp(get(api, a, "preset_count"), "5") == 0);
        CHECKF(std::strcmp(get(api, a, "preset_name"), "2 My Lead 1") == 0, "selection followed its program: '%s'", g_out);
        CHECKF(std::strcmp(get(api, c, "preset"), "4") == 0, "other instance follows too: %s", g_out);
        api->set_param(a, "program_delete", "1|2");                        // delete the program instance a has selected
        CHECK(std::strcmp(get(api, a, "preset_count"), "4") == 0);
        CHECKF(std::strcmp(get(api, a, "preset"), "1") == 0, "selection moves to the next program: %s", g_out);
        api->set_param(a, "program_delete", "9|3");
        CHECKF(std::strstr(get(api, a, "import_status"), "No such program") != nullptr, "status %s", g_out);
        CHECK(std::strcmp(get(api, a, "preset_count"), "4") == 0);

        // copy: from Factory and from a user bank, into another user bank
        api->set_param(a, "bank", "0");
        {
            AllocWindow win;
            api->set_param(a, "program_copy", "4|2");                      // Factory program 5 -> Upload Bank
            allocs = win.count();
        }
        CHECKF(allocs == 0, "%ld allocations during copy", allocs);
        CHECKF(std::strstr(get(api, a, "import_status"), "\"ok\":true") != nullptr, "status %s", g_out);
        CHECKF(std::strstr(get(api, a, "bank_names"), "\"banks\":[{\"name\":\"Factory\",\"count\":32},{\"name\":\"Fixture\",\"count\":4},{\"name\":\"Upload Bank\",\"count\":4}]") != nullptr, "bank_names %s", g_out);
        api->set_param(a, "bank", "2");
        CHECKF(std::strcmp(get(api, a, "preset_count"), "4") == 0, "count %s", g_out);
        api->set_param(a, "preset", "3");
        std::snprintf(want_name(), 64, "4 %s", factoryPresetName(4));
        CHECKF(std::strcmp(get(api, a, "preset_name"), want_name()) == 0, "copied factory program '%s'", g_out);
        api->set_param(a, "program_copy", "0|9");                          // no such bank
        CHECKF(std::strstr(get(api, a, "import_status"), "\"ok\":false") != nullptr, "status %s", g_out);

        // rename a bank
        api->set_param(a, "bank_rename", "2|Leads & Pads");
        CHECKF(std::strcmp(get(api, a, "bank_name"), "Leads & Pads") == 0, "bank name '%s'", g_out);

        // new bank: created empty and selected, the sound stays
        api->set_param(a, "cutoff", "0.42");
        api->set_param(a, "bank_new", "Favourites|1");
        CHECK(std::strcmp(get(api, a, "bank"), "3") == 0);
        CHECK(std::strcmp(get(api, a, "preset_count"), "0") == 0);
        CHECK(std::strcmp(get(api, a, "cutoff"), "0.4200") == 0);
        CHECKF(std::strstr(get(api, a, "bank_list"), "\"Favourites (0)\"") != nullptr, "bank_list %s", g_out);
        api->set_param(a, "program_copy", "0|3");                          // an empty bank has nothing to copy
        CHECKF(std::strstr(get(api, a, "import_status"), "\"ok\":false") != nullptr, "status %s", g_out);

        // delete a bank: instances inside it go back to Factory, banks after it shift down
        api->set_param(c, "bank", "3");
        api->set_param(a, "bank", "2");
        api->set_param(a, "bank_delete", "2|1");
        CHECKF(std::strstr(get(api, a, "bank_list"), "Leads") == nullptr, "bank_list %s", g_out);
        CHECK(std::strcmp(get(api, a, "bank"), "0") == 0);                 // a was inside the deleted bank
        CHECKF(std::strcmp(get(api, c, "bank"), "2") == 0, "c's bank index shifted down: %s", g_out);
        CHECK(std::strcmp(get(api, c, "bank_name"), "Favourites") == 0);
        api->set_param(a, "bank_delete", "0|2");                           // Factory cannot be deleted
        CHECKF(std::strstr(get(api, a, "import_status"), "No such bank") != nullptr, "status %s", g_out);

        // at most 8 user banks
        int made = 0;
        for (int i = 0; i < 12; ++i) {
            char v[32];
            std::snprintf(v, sizeof v, "B%d|%d", i, i);
            api->set_param(a, "bank_new", v);
            if (std::strstr(get(api, a, "import_status"), "\"ok\":true")) ++made;
        }
        CHECKF(made == 6, "created %d more banks (2 existed, 8 max)", made);
        CHECKF(std::strstr(get(api, a, "import_status"), "All 8 banks are in use") != nullptr, "status %s", g_out);
        api->destroy_instance(c);
    }

    std::printf("== save: store, update, export\n");
    {
        long allocs;
        api->set_param(a, "bank", "0");
        api->set_param(a, "preset", "6");
        api->set_param(a, "cutoff", "0.31");
        {
            AllocWindow win;
            api->set_param(a, "program_store", "1|My Saved Sound That Is Long");
            allocs = win.count();
        }
        CHECKF(allocs == 0, "%ld allocations during store", allocs);
        CHECKF(std::strstr(get(api, a, "import_status"), "\"ok\":true") != nullptr, "status %s", g_out);
        CHECK(std::strcmp(get(api, a, "bank"), "1") == 0);
        CHECK(std::strcmp(get(api, a, "preset"), "4") == 0);
        CHECK(std::strcmp(get(api, a, "preset_count"), "5") == 0);
        CHECKF(std::strncmp(get(api, a, "preset_name"), "5 My Saved Sound", 16) == 0, "name '%s'", g_out);
        CHECK(std::strcmp(get(api, a, "cutoff"), "0.3100") == 0);

        api->set_param(a, "cutoff", "0.77");
        api->set_param(a, "program_update", "1");
        CHECKF(std::strstr(get(api, a, "import_status"), "Updated") != nullptr, "status %s", g_out);
        api->set_param(a, "preset", "0");
        CHECK(std::strcmp(get(api, a, "cutoff"), "0.3100") != 0);
        api->set_param(a, "preset", "4");
        CHECK(std::strcmp(get(api, a, "cutoff"), "0.7700") == 0);

        api->set_param(a, "program_store", "0|x");                   // Factory cannot be stored into
        CHECKF(std::strstr(get(api, a, "import_status"), "\"ok\":false") != nullptr, "status %s", g_out);
        api->set_param(a, "bank", "0");
        api->set_param(a, "program_update", "2");                    // nor overwritten
        CHECKF(std::strstr(get(api, a, "import_status"), "\"ok\":false") != nullptr, "status %s", g_out);

        // export: the 5 programs of bank 1 come back in one chunk and parse as a bank
        {
            AllocWindow win;
            api->set_param(a, "bank_export", "1|0|1");
            allocs = win.count();
        }
        CHECKF(allocs == 0, "%ld allocations during export", allocs);
        const int n = api->get_param(a, "export_data", g_out, sizeof g_out);
        CHECKF(n > 0 && n < 40000, "export length %d", n);
        CHECKF(std::strstr(g_out, "\"ok\":true,\"bank\":1,\"name\":\"Fixture\",\"from\":0,\"total\":5") != nullptr, "export %.120s", g_out);
        CHECKF(std::strstr(g_out, "\"count\":5}") != nullptr, "export tail");
        const char* arr = std::strstr(g_out, "\"patches\":[");
        const char* end = std::strstr(g_out, "],\"count\"");
        CHECK(arr && end && end > arr);
        static TinyVPatch got[8];
        static char text[1 << 16];
        int tn = 0;
        if (arr && end) {
            text[tn++] = '[';
            const char* from = arr + 11;
            std::memcpy(text + tn, from, static_cast<size_t>(end - from));
            tn += static_cast<int>(end - from);
            text[tn++] = ']';
            text[tn] = 0;
        }
        const int parsed = parsePatchesJson(text, static_cast<size_t>(tn), got, 8);
        CHECKF(parsed == 5, "parsed %d patches", parsed);
        if (parsed == 5) {
            CHECK(std::strncmp(got[4].name, "My Saved Sound", 14) == 0);
            CHECK(std::fabs(got[4].values[P_CUTOFF] - 0.77f) < 1e-3f);
            CHECKF(std::strncmp(got[0].name, "Fixture", 7) == 0, "first name '%s'", got[0].name);
        }

        // Factory export is chunked (16 programs per chunk)
        api->set_param(a, "bank_export", "0|0|2");
        get(api, a, "export_data");
        CHECKF(std::strstr(g_out, "\"from\":0,\"total\":32") != nullptr && std::strstr(g_out, "\"count\":16}") != nullptr, "chunk 1 %.100s", g_out);
        api->set_param(a, "bank_export", "0|16|3");
        get(api, a, "export_data");
        CHECKF(std::strstr(g_out, "\"from\":16,\"total\":32") != nullptr && std::strstr(g_out, "\"count\":16}") != nullptr, "chunk 2 %.100s", g_out);
        api->set_param(a, "bank_export", "0|32|4");
        get(api, a, "export_data");
        CHECKF(std::strstr(g_out, "\"ok\":true") != nullptr && std::strstr(g_out, "\"count\":0}") != nullptr, "past the end %.100s", g_out);
        api->set_param(a, "bank_export", "0|99|5");
        get(api, a, "export_data");
        CHECKF(std::strstr(g_out, "\"ok\":false") != nullptr, "bad range %s", g_out);
        api->set_param(a, "bank_export", "99|0|6");
        get(api, a, "export_data");
        CHECKF(std::strstr(g_out, "\"ok\":false") != nullptr, "bad bank %s", g_out);
        CHECKF(std::strstr(get(api, a, "chain_params"), "\"export_data\"") != nullptr, "export_data is declared as an extra key");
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
