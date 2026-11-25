// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV for Ableton Move - Schwung native plugin (API v2) wrapper.
//
// Everything here runs on Schwung's SPI audio callback (set_param, get_param, on_midi, render_block) except
// create_instance / destroy_instance, which run on its loader thread. So: no allocation, no locks, no file I/O outside
// create_instance. Instances live in a static pool; the engine is only ever driven through TinyVEngine's public API.
//
// Keys (besides every parameter key in dsp/TinyVParams.h, plain units, enums as option index):
//   set  preset <n>              load program n of the current bank        get  preset, preset_count, preset_name[:n]
//   set  bank <0|1>              0 = Factory, 1 = Imported                 get  bank, bank_name, bank_list, bank_names
//   set  state <json>            restore {"v":1,"bank":b,"preset":p,"patch":{...}}            get  state
//   set  patch_json <json>       load one TinyV patch                      get  patch_json
//   set  patch_name <text>       rename the current program
//   set  import <seq>/<total>/<file name>|<base64>   chunked bank upload from the remote UI (see below)
//   set  bank_clear              forget the imported bank                  get  import_status
//   set  all_notes_off                                                     get  voices (bit mask), name, chain_params,
//                                                                               ui_hierarchy
// Import protocol: the file is base64 encoded and cut into chunks; every chunk value is padded to >= 256 bytes so all
// of them take Schwung's serialized mailbox path (values under 256 bytes use a different path and may overtake larger
// ones). Chunk 0 resets the upload; when chunk total-1 arrives the bytes are parsed by VStationImporter (bounded,
// allocation-free) into the Imported bank and its first program is loaded.
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../dsp/TinyVEngine.h"
#include "../presets/FactoryPresets.h"
#include "../presets/PatchJson.h"
#include "../presets/VStationImporter.h"
#include "BankScan.h"
#include "MoveMeta.h"
#include "schwung_api.h"

using namespace tinyv;

namespace {

constexpr int kMaxInstances = 4;
constexpr int kMaxUserPatches = 512;
constexpr size_t kStageCap = 1 << 19;   // 512 KB upload limit
constexpr int kChunk = TinyVEngine::kMaxBlock;

struct Instance {
    TinyVEngine engine{ 44100.0f };
    bool used = false;
    int bank = 0;
    int preset = 0;
    float tempo = 120.0f;
    float L[kChunk];
    float R[kChunk];
};

Instance g_pool[kMaxInstances];
const host_api_v1_t* g_host = nullptr;
float g_sampleRate = static_cast<float>(MOVE_SAMPLE_RATE);

// Imported bank (shared by all instances)
TinyVPatch g_user[kMaxUserPatches];
int g_userCount = 0;
char g_userName[40] = "Imported";
bool g_scanned = false;

// Upload staging
uint8_t g_stage[kStageCap];
size_t g_stageLen = 0;
int g_stageNext = -1;          // next expected chunk, -1 = idle
bool g_stageOverflow = false;
char g_stageName[64] = { 0 };
char g_status[256] = "{\"rev\":0,\"ok\":true,\"count\":0,\"message\":\"\"}";
int g_statusRev = 0;

int bankSize(int bank) { return bank == 1 ? g_userCount : kFactoryPresetCount; }

void escapeJson(char* out, size_t cap, const char* in)
{
    size_t o = 0;
    for (; in && *in && o + 3 < cap; ++in) {
        const unsigned char c = static_cast<unsigned char>(*in);
        if (c == '"' || c == '\\') { out[o++] = '\\'; out[o++] = static_cast<char>(c); }
        else out[o++] = (c >= 32 && c < 127) ? static_cast<char>(c) : '?';
    }
    out[o] = 0;
}

void setStatus(bool ok, int count, const char* msg)
{
    char m[160];
    escapeJson(m, sizeof m, msg);
    std::snprintf(g_status, sizeof g_status, "{\"rev\":%d,\"ok\":%s,\"count\":%d,\"bank\":%d,\"message\":\"%s\"}",
                  ++g_statusRev, ok ? "true" : "false", count, g_userCount, m);
}

const char* presetNameAt(int bank, int idx)
{
    if (bank == 1) return (idx >= 0 && idx < g_userCount) ? g_user[idx].name : "";
    return factoryPresetName(idx);
}

void loadProgram(Instance& in, int bank, int idx)
{
    if (bank == 1 && g_userCount == 0) bank = 0;
    const int n = bankSize(bank);
    if (n <= 0) return;
    idx = idx < 0 ? 0 : (idx >= n ? n - 1 : idx);
    in.bank = bank;
    in.preset = idx;
    if (bank == 1) {
        in.engine.loadPatch(g_user[idx]);
    } else {
        TinyVPatch p;
        buildFactoryPreset(idx, p);
        in.engine.loadPatch(p);
    }
}

int putStr(char* buf, int cap, const char* s)
{
    const size_t n = std::strlen(s);
    if (static_cast<int>(n) >= cap) return -1;
    std::memcpy(buf, s, n + 1);
    return static_cast<int>(n);
}

#if defined(__GNUC__)
int putFmt(char* buf, int cap, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
#endif
int putFmt(char* buf, int cap, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    const int n = std::vsnprintf(buf, static_cast<size_t>(cap), fmt, ap);
    va_end(ap);
    return (n < 0 || n >= cap) ? -1 : n;
}

// ---- base64 upload -------------------------------------------------------------------------------------------------
int b64val(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+' || c == '-') return 62;
    if (c == '/' || c == '_') return 63;
    return -1;
}

void appendBase64(const char* s)
{
    uint32_t acc = 0;
    int bits = 0;
    for (; *s; ++s) {
        const int v = b64val(*s);
        if (v < 0) continue;   // padding, whitespace
        acc = (acc << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (g_stageLen < kStageCap) g_stage[g_stageLen++] = static_cast<uint8_t>((acc >> bits) & 0xFF);
            else g_stageOverflow = true;
        }
    }
}

void finishImport(Instance& in)
{
    g_stageNext = -1;
    if (g_stageOverflow) { setStatus(false, 0, "File too large (512 KB max)"); return; }
    char hint[64];
    std::snprintf(hint, sizeof hint, "%s", g_stageName);
    if (char* dot = std::strrchr(hint, '.')) *dot = 0;
    // Parse into the tail of the user bank first so a failed import leaves the current bank intact.
    static TinyVPatch tmp[kMaxUserPatches];
    const ImportResult r = VStationImporter::importAny(g_stage, g_stageLen, tmp, kMaxUserPatches, hint);
    if (r.count <= 0) { setStatus(false, 0, r.message[0] ? r.message : "No patches found"); return; }
    std::memcpy(g_user, tmp, sizeof(TinyVPatch) * static_cast<size_t>(r.count));
    g_userCount = r.count;
    std::snprintf(g_userName, sizeof g_userName, "%.32s", hint[0] ? hint : "Imported");
    loadProgram(in, 1, 0);
    setStatus(true, r.count, r.message);
}

void handleImportChunk(Instance& in, const char* val)
{
    char* end = nullptr;
    const long seq = std::strtol(val, &end, 10);
    if (!end || *end != '/') { setStatus(false, 0, "Malformed upload"); return; }
    const long total = std::strtol(end + 1, &end, 10);
    if (!end || *end != '/' || total <= 0 || seq < 0 || seq >= total) { setStatus(false, 0, "Malformed upload"); return; }
    const char* name = end + 1;
    const char* bar = std::strchr(name, '|');
    if (!bar) { setStatus(false, 0, "Malformed upload"); return; }
    if (seq == 0) {
        g_stageLen = 0;
        g_stageOverflow = false;
        const size_t nl = static_cast<size_t>(bar - name) < sizeof g_stageName - 1 ? static_cast<size_t>(bar - name) : sizeof g_stageName - 1;
        std::memcpy(g_stageName, name, nl);
        g_stageName[nl] = 0;
        g_stageNext = 0;
    }
    if (seq != g_stageNext) { g_stageNext = -1; setStatus(false, 0, "Upload chunks out of order - try again"); return; }
    appendBase64(bar + 1);
    g_stageNext = static_cast<int>(seq + 1);
    if (seq == total - 1) finishImport(in);
}

// ---- state ---------------------------------------------------------------------------------------------------------
int writeState(Instance& in, char* buf, int cap)
{
    const int head = putFmt(buf, cap, "{\"v\":1,\"bank\":%d,\"preset\":%d,\"patch\":", in.bank, in.preset);
    if (head < 0) return -1;
    TinyVPatch p;
    in.engine.storePatch(p);
    const int body = writePatchJson(p, buf + head, cap - head);
    if (body < 0 || head + body + 2 > cap) return -1;
    buf[head + body] = '}';
    buf[head + body + 1] = 0;
    return head + body + 1;
}

void readState(Instance& in, const char* val)
{
    const char* b = std::strstr(val, "\"bank\":");
    const char* p = std::strstr(val, "\"preset\":");
    const char* patch = std::strstr(val, "\"patch\":");
    int bank = b ? std::atoi(b + 7) : 0;
    const int preset = p ? std::atoi(p + 9) : 0;
    if (bank == 1 && g_userCount == 0) bank = 0;
    TinyVPatch pt;
    if (patch && parsePatchesJson(patch + 8, std::strlen(patch + 8), &pt, 1) == 1) {
        in.bank = bank;
        in.preset = preset < 0 ? 0 : (preset >= bankSize(bank) ? 0 : preset);
        in.engine.loadPatch(pt);          // the saved sound, edits included
    } else {
        loadProgram(in, bank, preset);
    }
}

// ---- plugin API ----------------------------------------------------------------------------------------------------
void* createInstance(const char* moduleDir, const char* /*jsonDefaults*/)
{
    if (!g_scanned && moduleDir) {   // loader thread: the one place file I/O is allowed
        char dir[512];
        if (std::snprintf(dir, sizeof dir, "%s/banks", moduleDir) < static_cast<int>(sizeof dir)) {
            int count = 0;
            char name[40];
            if (move::scanBankFolder(dir, g_user, kMaxUserPatches, &count, name, sizeof name) > 0) {
                g_userCount = count;
                std::snprintf(g_userName, sizeof g_userName, "%s", name);
            }
        }
        g_scanned = true;
    }
    for (Instance& in : g_pool) {
        if (in.used) continue;
        in.used = true;
        in.engine.setSampleRate(g_sampleRate);
        in.tempo = 120.0f;
        loadProgram(in, 0, 0);
        return &in;
    }
    return nullptr;
}

void destroyInstance(void* instance)
{
    if (Instance* in = static_cast<Instance*>(instance)) {
        in->engine.allNotesOff();
        in->used = false;
    }
}

void onMidi(void* instance, const uint8_t* msg, int len, int /*source*/)
{
    Instance* in = static_cast<Instance*>(instance);
    if (!in || !msg || len < 1) return;
    const uint8_t st = msg[0] & 0xF0;
    const uint8_t d1 = len > 1 ? msg[1] & 0x7F : 0;
    const uint8_t d2 = len > 2 ? msg[2] & 0x7F : 0;
    switch (st) {
    case 0x90:
        if (d2) in->engine.noteOn(d1, d2 / 127.0f);
        else in->engine.noteOff(d1);
        break;
    case 0x80: in->engine.noteOff(d1); break;
    case 0xB0: in->engine.controlChange(d1, d2 / 127.0f); break;
    case 0xE0: in->engine.pitchBend(static_cast<float>((d2 << 7) | d1) / 8192.0f - 1.0f); break;
    default: break;
    }
}

void setParam(void* instance, const char* key, const char* val)
{
    Instance* in = static_cast<Instance*>(instance);
    if (!in || !key || !val) return;
    const size_t kl = std::strlen(key);

    if (std::strcmp(key, "state") == 0 || (kl > 6 && std::strcmp(key + kl - 6, ":state") == 0)) { readState(*in, val); return; }
    if (std::strcmp(key, "import") == 0) { handleImportChunk(*in, val); return; }
    if (std::strcmp(key, "preset") == 0) { loadProgram(*in, in->bank, std::atoi(val)); return; }
    if (std::strcmp(key, "bank") == 0) { loadProgram(*in, std::atoi(val) == 1 ? 1 : 0, 0); return; }
    if (std::strcmp(key, "all_notes_off") == 0) { in->engine.allNotesOff(); return; }
    if (std::strcmp(key, "patch_name") == 0) { in->engine.setPatchName(val); return; }
    if (std::strcmp(key, "patch_json") == 0) {
        TinyVPatch p;
        if (parsePatchesJson(val, std::strlen(val), &p, 1) == 1) in->engine.loadPatch(p);
        return;
    }
    if (std::strcmp(key, "bank_clear") == 0) {
        g_userCount = 0;
        if (in->bank == 1) loadProgram(*in, 0, 0);
        setStatus(true, 0, "Imported bank cleared");
        return;
    }
    const int id = findParam(key);
    if (id >= 0 && !(kParams[id].flags & PF_NOT_IN_PATCH)) in->engine.setParameterValue(id, std::strtof(val, nullptr));
}

int getParam(void* instance, const char* key, char* buf, int cap)
{
    Instance* in = static_cast<Instance*>(instance);
    if (!in || !key || !buf || cap < 1) return -1;

    if (std::strcmp(key, "chain_params") == 0) return move::chainParamsJson(buf, cap);
    if (std::strcmp(key, "ui_hierarchy") == 0) return move::uiHierarchyJson(buf, cap);
    if (std::strcmp(key, "name") == 0) return putStr(buf, cap, move::kModuleName);
    if (std::strcmp(key, "state") == 0) return writeState(*in, buf, cap);
    if (std::strcmp(key, "preset") == 0) return putFmt(buf, cap, "%d", in->preset);
    if (std::strcmp(key, "preset_count") == 0) return putFmt(buf, cap, "%d", bankSize(in->bank));
    if (std::strcmp(key, "preset_name") == 0 || std::strcmp(key, "patch_name") == 0)
        return putFmt(buf, cap, "%d %s", in->preset + 1, in->engine.patchName());
    if (std::strncmp(key, "preset_name:", 12) == 0) {
        const int i = std::atoi(key + 12);
        if (i < 0 || i >= bankSize(in->bank)) return -1;
        return putFmt(buf, cap, "%d %s", i + 1, presetNameAt(in->bank, i));
    }
    if (std::strcmp(key, "bank") == 0) return putFmt(buf, cap, "%d", in->bank);
    if (std::strcmp(key, "bank_name") == 0) return putStr(buf, cap, in->bank == 1 ? g_userName : "Factory");
    if (std::strcmp(key, "bank_list") == 0) {
        char nm[96];
        escapeJson(nm, sizeof nm, g_userName);
        if (g_userCount > 0)
            return putFmt(buf, cap, "[{\"index\":0,\"label\":\"Factory (%d)\"},{\"index\":1,\"label\":\"%s (%d)\"}]", kFactoryPresetCount, nm, g_userCount);
        return putFmt(buf, cap, "[{\"index\":0,\"label\":\"Factory (%d)\"}]", kFactoryPresetCount);
    }
    if (std::strcmp(key, "bank_names") == 0) {   // the current bank's program names, for the remote UI's list
        int len = putFmt(buf, cap, "{\"bank\":%d,\"names\":[", in->bank);
        if (len < 0) return -1;
        const int n = bankSize(in->bank);
        for (int i = 0; i < n; ++i) {
            char nm[40];
            escapeJson(nm, sizeof nm, presetNameAt(in->bank, i));
            const int w = putFmt(buf + len, cap - len, "%s\"%s\"", i ? "," : "", nm);
            if (w < 0) return -1;
            len += w;
        }
        const int w = putStr(buf + len, cap - len, "]}");
        return w < 0 ? -1 : len + w;
    }
    if (std::strcmp(key, "voices") == 0) return putFmt(buf, cap, "%u", static_cast<unsigned>(in->engine.activeVoiceMask()));
    if (std::strcmp(key, "import_status") == 0) return putStr(buf, cap, g_status);
    if (std::strcmp(key, "patch_json") == 0) {
        TinyVPatch p;
        in->engine.storePatch(p);
        return writePatchJson(p, buf, cap);
    }
    const int id = findParam(key);
    if (id < 0) return -1;
    const float v = in->engine.getParameterValue(id);
    if (paramIsStepped(id)) return putFmt(buf, cap, "%d", static_cast<int>(v));   // ints; enums are 0-based option indices
    return putFmt(buf, cap, "%.4f", static_cast<double>(v));
}

int getError(void* /*instance*/, char* buf, int cap)
{
    if (buf && cap > 0) buf[0] = 0;
    return 0;
}

void renderBlock(void* instance, int16_t* out, int frames)
{
    Instance* in = static_cast<Instance*>(instance);
    if (!out || frames <= 0) return;
    if (!in) { std::memset(out, 0, static_cast<size_t>(frames) * 2u * sizeof(int16_t)); return; }
    if (g_host && g_host->get_bpm) {
        const float bpm = g_host->get_bpm();
        if (bpm >= 20.0f && bpm <= 300.0f && (bpm - in->tempo > 0.01f || in->tempo - bpm > 0.01f)) {
            in->tempo = bpm;
            in->engine.setParameterValue(P_TEMPO, bpm);
        }
    }
    int done = 0;
    while (done < frames) {
        const int n = (frames - done) < kChunk ? (frames - done) : kChunk;
        in->engine.processBlock(in->L, in->R, n);
        for (int i = 0; i < n; ++i) {
            const float l = in->L[i] * 32767.0f, r = in->R[i] * 32767.0f;
            out[2 * (done + i)] = static_cast<int16_t>(l > 32767.0f ? 32767.0f : (l < -32768.0f ? -32768.0f : l));
            out[2 * (done + i) + 1] = static_cast<int16_t>(r > 32767.0f ? 32767.0f : (r < -32768.0f ? -32768.0f : r));
        }
        done += n;
    }
}

plugin_api_v2_t g_api = {
    MOVE_PLUGIN_API_VERSION_2, createInstance, destroyInstance, onMidi, setParam, getParam, getError, renderBlock
};

} // namespace

// Pure virtual calls cannot happen (ArpSink is only implemented by TinyVEngine); define the hook so no C++ runtime
// support library is needed in dsp.so.
#if defined(TINYV_MOVE_DSO)
extern "C" void __cxa_pure_virtual() { std::abort(); }
#endif

#if defined(__GNUC__)
#define TINYV_EXPORT __attribute__((visibility("default")))
#else
#define TINYV_EXPORT
#endif

extern "C" TINYV_EXPORT plugin_api_v2_t* move_plugin_init_v2(const host_api_v1_t* host)
{
    g_host = host;
    if (host && host->sample_rate > 0) g_sampleRate = static_cast<float>(host->sample_rate);
    return &g_api;
}
