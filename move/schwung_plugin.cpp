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
//   set  bank <b>                0 = Factory, 1..8 = user banks            get  bank, bank_name, bank_list, bank_names
//   set  state <json>            restore {"v":1,"bank":b,"preset":p,"patch":{...}}            get  state
//   set  patch_json <json>       load one TinyV patch                      get  patch_json
//   set  patch_name <text>       rename the current program
//   set  import <seq>/<total>/<target>/<file name>|<base64>   chunked upload from the remote UI (see below)
//   set  bank_new <name>|<x>     create an empty user bank and select it   get  import_status
//   set  bank_rename <b>|<name>  rename user bank b
//   set  bank_delete <b>|<x>     delete user bank b (instances using it return to Factory)
//   set  program_delete <n>|<x>  remove program n from the selected user bank
//   set  program_rename <n>|<name>   rename program n of the selected user bank
//   set  program_copy <n>|<b>    copy program n of the selected bank (Factory too) to the end of user bank b
//   set  program_store <b>|<name>   add the CURRENT sound (name optional) to the end of user bank b and select it
//   set  program_update <x>      overwrite the selected user-bank program with the current sound
//   set  bank_export <b>|<from>|<x>  serialise up to 16 programs of bank b (0 = Factory) starting at <from>;
//                                get  export_data = {"rev","ok","bank","name","from","total","patches":[...],"count"}
//   (<x> is a nonce, so two identical commands in a row are never mistaken for one)
//   set  all_notes_off                                                     get  voices (bit mask), name, chain_params,
//                                                                               ui_hierarchy
// Banks: Factory (32 programs compiled in) plus up to 8 user banks of up to 512 programs. At create time every patch file
// in <module>/banks/ and then in the user folder /data/UserData/schwung/tinyv_banks/ becomes one user bank (a user file with
// the same bank name replaces the module's). The remote UI can add, rename and delete banks and programs; those edits live
// in memory (file I/O is not allowed on the audio thread). To keep them the remote UI reads a bank back with bank_export and
// uploads it as a .json file into the user folder through the manager's file API; the next module load picks it up.
// Import protocol: the file is base64 encoded and cut into chunks; every chunk value is padded to >= 256 bytes so all
// of them take Schwung's serialized mailbox path (values under 256 bytes use a different path and may overtake larger
// ones). Chunk 0 resets the upload; when chunk total-1 arrives the bytes are parsed by VStationImporter (bounded,
// allocation-free). <target> 0 puts the programs in a NEW bank named after the file, k > 0 appends them to user bank k;
// the first new program is loaded.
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
constexpr int kMaxBanks = 8;                                  // user banks; bank index 0 is Factory, user banks are 1..8
constexpr int kMaxUserPatches = move::kBankMaxPatches;        // programs per user bank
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

// User banks (shared by all instances). g_order maps the bank index (1..) to a storage slot, so deleting a bank never moves patches.
struct UserBank {
    char name[40];
    int count;
    TinyVPatch p[kMaxUserPatches];
};
UserBank g_banks[kMaxBanks];
int g_order[kMaxBanks];
int g_nBanks = 0;
bool g_scanned = false;

// Upload staging
uint8_t g_stage[kStageCap];
size_t g_stageLen = 0;
int g_stageNext = -1;          // next expected chunk, -1 = idle
int g_stageTarget = 0;         // 0 = new bank, k = append to user bank k
bool g_stageOverflow = false;
char g_stageName[64] = { 0 };
char g_status[256] = "{\"rev\":0,\"ok\":true,\"count\":0,\"message\":\"\"}";
int g_statusRev = 0;
constexpr int kExportCap = 40000;
constexpr int kExportPerChunk = 16;
char g_export[kExportCap] = "{\"rev\":0,\"ok\":false}";
int g_exportRev = 0;

int numBanks() { return 1 + g_nBanks; }
UserBank* userBank(int b) { return (b >= 1 && b <= g_nBanks) ? &g_banks[g_order[b - 1]] : nullptr; }
int bankSize(int b)
{
    if (b == 0) return kFactoryPresetCount;
    const UserBank* u = userBank(b);
    return u ? u->count : 0;
}
const char* bankNameOf(int b)
{
    const UserBank* u = userBank(b);
    return u ? u->name : "Factory";
}

void setBankName(char* out, const char* s)
{
    size_t n = 0;
    for (; s && s[n] && s[n] != '|' && n < 32; ++n) {
        const unsigned char c = static_cast<unsigned char>(s[n]);
        out[n] = (c >= 32 && c < 127) ? static_cast<char>(c) : ' ';
    }
    while (n > 0 && out[n - 1] == ' ') --n;
    if (n == 0) { std::memcpy(out, "Bank", 4); n = 4; }
    out[n] = 0;
}

// Creates an empty user bank; returns its index, or -1 when all 8 are in use.
int createBank(const char* name)
{
    if (g_nBanks >= kMaxBanks) return -1;
    bool used[kMaxBanks] = {};
    for (int i = 0; i < g_nBanks; ++i) used[g_order[i]] = true;
    int slot = 0;
    while (used[slot]) ++slot;
    g_banks[slot].count = 0;
    setBankName(g_banks[slot].name, name);
    g_order[g_nBanks++] = slot;
    return g_nBanks;
}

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
    std::snprintf(g_status, sizeof g_status, "{\"rev\":%d,\"ok\":%s,\"count\":%d,\"message\":\"%s\"}",
                  ++g_statusRev, ok ? "true" : "false", count, m);
}

const char* presetNameAt(int bank, int idx)
{
    if (bank == 0) return factoryPresetName(idx);
    const UserBank* u = userBank(bank);
    return (u && idx >= 0 && idx < u->count) ? u->p[idx].name : "";
}

void loadProgram(Instance& in, int bank, int idx)
{
    if (bank < 0 || bank >= numBanks()) bank = 0;
    const int n = bankSize(bank);
    in.bank = bank;
    if (n <= 0) { in.preset = 0; return; }       // an empty bank: the current sound stays
    idx = idx < 0 ? 0 : (idx >= n ? n - 1 : idx);
    in.preset = idx;
    if (bank != 0) {
        in.engine.loadPatch(userBank(bank)->p[idx]);
    } else {
        TinyVPatch p;
        buildFactoryPreset(idx, p);
        in.engine.loadPatch(p);
    }
}

// Program `removed` left bank b: keep every instance's selection valid.
void afterProgramRemoved(int b, int removed)
{
    const int n = bankSize(b);
    for (Instance& o : g_pool) {
        if (!o.used || o.bank != b) continue;
        if (n == 0) o.preset = 0;
        else if (o.preset == removed) loadProgram(o, b, removed < n ? removed : n - 1);
        else if (o.preset > removed) --o.preset;       // same sound, its index moved down
    }
}

int sepAt(const char* val) { const char* bar = std::strchr(val, '|'); return bar ? static_cast<int>(bar - val) : -1; }

void deleteProgram(const Instance& in, const char* val)
{
    UserBank* u = userBank(in.bank);
    const int n = std::atoi(val);
    if (!u) { setStatus(false, 0, "Select a user bank first"); return; }
    if (n < 0 || n >= u->count) { setStatus(false, 0, "No such program"); return; }
    char msg[96];
    std::snprintf(msg, sizeof msg, "Deleted %.16s", u->p[n].name);
    std::memmove(&u->p[n], &u->p[n + 1], sizeof(TinyVPatch) * static_cast<size_t>(u->count - n - 1));
    --u->count;
    afterProgramRemoved(in.bank, n);
    setStatus(true, 0, msg);
}

void renameProgram(const Instance& in, const char* val)
{
    UserBank* u = userBank(in.bank);
    const int n = std::atoi(val), at = sepAt(val);
    if (!u) { setStatus(false, 0, "Select a user bank first"); return; }
    if (at < 0 || n < 0 || n >= u->count) { setStatus(false, 0, "No such program"); return; }
    u->p[n].setName(val + at + 1);
    for (Instance& o : g_pool)
        if (o.used && o.bank == in.bank && o.preset == n) o.engine.setPatchName(u->p[n].name);
    char msg[96];
    std::snprintf(msg, sizeof msg, "Renamed to %.16s", u->p[n].name);
    setStatus(true, 0, msg);
}

void copyProgram(const Instance& in, const char* val)
{
    const int n = std::atoi(val), at = sepAt(val);
    UserBank* dst = at < 0 ? nullptr : userBank(std::atoi(val + at + 1));
    if (!dst) { setStatus(false, 0, "Choose a user bank to copy to"); return; }
    if (n < 0 || n >= bankSize(in.bank)) { setStatus(false, 0, "No such program"); return; }
    if (dst->count >= kMaxUserPatches) { setStatus(false, 0, "That bank is full (512 programs)"); return; }
    if (in.bank == 0) buildFactoryPreset(n, dst->p[dst->count]);
    else dst->p[dst->count] = userBank(in.bank)->p[n];
    ++dst->count;
    char msg[96];
    std::snprintf(msg, sizeof msg, "Copied %.16s to %.30s", dst->p[dst->count - 1].name, dst->name);
    setStatus(true, 0, msg);
}

// Add the instance's current sound to the end of user bank dst (name optional) and select it.
void storeProgram(Instance& in, const char* val)
{
    const int at = sepAt(val);
    const int dest = std::atoi(val);
    UserBank* dst = userBank(dest);
    if (!dst) { setStatus(false, 0, "Choose a user bank to save into"); return; }
    if (dst->count >= kMaxUserPatches) { setStatus(false, 0, "That bank is full (512 programs)"); return; }
    TinyVPatch& p = dst->p[dst->count];
    in.engine.storePatch(p);
    if (at >= 0 && val[at + 1]) p.setName(val + at + 1);
    ++dst->count;
    loadProgram(in, dest, dst->count - 1);
    char msg[96];
    std::snprintf(msg, sizeof msg, "Saved %.16s to %.30s", p.name, dst->name);
    setStatus(true, 0, msg);
}

// Overwrite the selected user-bank program with the instance's current sound.
void updateProgram(Instance& in)
{
    UserBank* u = userBank(in.bank);
    if (!u) { setStatus(false, 0, "Select a user bank first"); return; }
    if (in.preset < 0 || in.preset >= u->count) { setStatus(false, 0, "No program selected"); return; }
    in.engine.storePatch(u->p[in.preset]);
    char msg[96];
    std::snprintf(msg, sizeof msg, "Updated %.16s", u->p[in.preset].name);
    setStatus(true, 0, msg);
}

// Serialise the next few programs of bank b for the remote UI (it assembles the file and uploads it).
void exportBank(const char* val)
{
    static TinyVPatch tmp;
    static char one[6144];
    const int b = std::atoi(val);
    const int at = sepAt(val);
    const int from = at < 0 ? 0 : std::atoi(val + at + 1);
    const int total = (b >= 0 && b < numBanks()) ? bankSize(b) : -1;
    if (total < 0 || from < 0 || from > total) {
        std::snprintf(g_export, sizeof g_export, "{\"rev\":%d,\"ok\":false}", ++g_exportRev);
        return;
    }
    char nm[96];
    escapeJson(nm, sizeof nm, bankNameOf(b));
    int len = std::snprintf(g_export, sizeof g_export, "{\"rev\":%d,\"ok\":true,\"bank\":%d,\"name\":\"%s\",\"from\":%d,\"total\":%d,\"patches\":[",
                            ++g_exportRev, b, nm, from, total);
    int count = 0;
    for (int i = from; i < total && count < kExportPerChunk; ++i) {
        const TinyVPatch* src = &tmp;
        if (b == 0) buildFactoryPreset(i, tmp);
        else src = &userBank(b)->p[i];
        const int n = writePatchJson(*src, one, sizeof one);
        if (n < 0 || len + n + 48 > kExportCap) break;
        if (count) g_export[len++] = ',';
        std::memcpy(g_export + len, one, static_cast<size_t>(n));
        len += n;
        ++count;
    }
    std::snprintf(g_export + len, static_cast<size_t>(kExportCap - len), "],\"count\":%d}", count);
}

void deleteBank(const char* val)
{
    const int b = std::atoi(val);
    if (b < 1 || b > g_nBanks) { setStatus(false, 0, "No such bank"); return; }
    char msg[96];
    std::snprintf(msg, sizeof msg, "Deleted bank %.30s", bankNameOf(b));
    for (int i = b - 1; i < g_nBanks - 1; ++i) g_order[i] = g_order[i + 1];
    --g_nBanks;
    for (Instance& o : g_pool) {
        if (!o.used) continue;
        if (o.bank == b) loadProgram(o, 0, 0);
        else if (o.bank > b) --o.bank;
    }
    setStatus(true, 0, msg);
}

void renameBank(const char* val)
{
    const int b = std::atoi(val), at = sepAt(val);
    UserBank* u = userBank(b);
    if (!u || at < 0) { setStatus(false, 0, "No such bank"); return; }
    setBankName(u->name, val + at + 1);
    char msg[96];
    std::snprintf(msg, sizeof msg, "Bank renamed to %.30s", u->name);
    setStatus(true, 0, msg);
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
    if (g_stageTarget < 0 || g_stageTarget > g_nBanks) { setStatus(false, 0, "No such bank"); return; }
    // Parse into scratch first so a failed import leaves every bank intact.
    static TinyVPatch tmp[kMaxUserPatches];
    const ImportResult r = VStationImporter::importAny(g_stage, g_stageLen, tmp, kMaxUserPatches, hint);
    if (r.count <= 0) { setStatus(false, 0, r.message[0] ? r.message : "No patches found"); return; }
    int dest = g_stageTarget;
    if (dest == 0) {
        dest = createBank(hint[0] ? hint : "Imported");
        if (dest < 0) { setStatus(false, 0, "All 8 banks are in use - delete one first"); return; }
    }
    UserBank* u = userBank(dest);
    const int room = kMaxUserPatches - u->count;
    const int take = r.count < room ? r.count : room;
    if (take <= 0) { setStatus(false, 0, "That bank is full (512 programs)"); return; }
    const int first = u->count;
    std::memcpy(&u->p[first], tmp, sizeof(TinyVPatch) * static_cast<size_t>(take));
    u->count += take;
    loadProgram(in, dest, first);
    if (take < r.count) {
        char msg[96];
        std::snprintf(msg, sizeof msg, "Bank full: added %d of %d programs", take, r.count);
        setStatus(true, take, msg);
    } else {
        setStatus(true, take, r.message);
    }
}

void handleImportChunk(Instance& in, const char* val)
{
    char* end = nullptr;
    const long seq = std::strtol(val, &end, 10);
    if (!end || *end != '/') { setStatus(false, 0, "Malformed upload"); return; }
    const long total = std::strtol(end + 1, &end, 10);
    if (!end || *end != '/' || total <= 0 || seq < 0 || seq >= total) { setStatus(false, 0, "Malformed upload"); return; }
    const long target = std::strtol(end + 1, &end, 10);
    if (!end || *end != '/') { setStatus(false, 0, "Malformed upload"); return; }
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
        g_stageTarget = static_cast<int>(target);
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
    if (bank < 0 || bank >= numBanks()) bank = 0;
    TinyVPatch pt;
    if (patch && parsePatchesJson(patch + 8, std::strlen(patch + 8), &pt, 1) == 1) {
        in.bank = bank;
        in.preset = preset < 0 ? 0 : (preset >= bankSize(bank) ? 0 : preset);
        in.engine.loadPatch(pt);          // the saved sound, edits included
    } else {
        loadProgram(in, bank, preset);
    }
}

void scanSink(void* /*ctx*/, const char* name, const TinyVPatch* patches, int count)
{
    char probe[40];
    setBankName(probe, name);
    int b = -1;
    for (int i = 1; i <= g_nBanks && b < 0; ++i)       // a later file with the same bank name replaces the earlier one
        if (std::strcmp(userBank(i)->name, probe) == 0) b = i;
    if (b < 0) b = createBank(name);
    if (b < 0) return;
    UserBank* u = userBank(b);
    u->count = count < kMaxUserPatches ? count : kMaxUserPatches;
    std::memcpy(u->p, patches, sizeof(TinyVPatch) * static_cast<size_t>(u->count));
}

// ---- plugin API ----------------------------------------------------------------------------------------------------
void* createInstance(const char* moduleDir, const char* /*jsonDefaults*/)
{
    if (!g_scanned && moduleDir) {   // loader thread: the one place file I/O is allowed
        char dir[512];
        if (std::snprintf(dir, sizeof dir, "%s/banks", moduleDir) < static_cast<int>(sizeof dir))
            move::scanBankFolder(dir, scanSink, nullptr, kMaxBanks);      // one user bank per file
        const char* userDir = std::getenv("TINYV_USER_BANKS");              // tests point this elsewhere
        move::scanBankFolder(userDir && *userDir ? userDir : "/data/UserData/schwung/tinyv_banks", scanSink, nullptr, kMaxBanks);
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
    if (std::strcmp(key, "bank") == 0) { loadProgram(*in, std::atoi(val), 0); return; }
    if (std::strcmp(key, "all_notes_off") == 0) { in->engine.allNotesOff(); return; }
    if (std::strcmp(key, "patch_name") == 0) { in->engine.setPatchName(val); return; }
    if (std::strcmp(key, "patch_json") == 0) {
        TinyVPatch p;
        if (parsePatchesJson(val, std::strlen(val), &p, 1) == 1) in->engine.loadPatch(p);
        return;
    }
    if (std::strcmp(key, "bank_new") == 0) {
        const int b = createBank(val);
        if (b < 0) { setStatus(false, 0, "All 8 banks are in use - delete one first"); return; }
        loadProgram(*in, b, 0);
        char msg[96];
        std::snprintf(msg, sizeof msg, "Created bank %.30s", bankNameOf(b));
        setStatus(true, 0, msg);
        return;
    }
    if (std::strcmp(key, "bank_rename") == 0) { renameBank(val); return; }
    if (std::strcmp(key, "bank_delete") == 0) { deleteBank(val); return; }
    if (std::strcmp(key, "program_delete") == 0) { deleteProgram(*in, val); return; }
    if (std::strcmp(key, "program_rename") == 0) { renameProgram(*in, val); return; }
    if (std::strcmp(key, "program_copy") == 0) { copyProgram(*in, val); return; }
    if (std::strcmp(key, "program_store") == 0) { storeProgram(*in, val); return; }
    if (std::strcmp(key, "program_update") == 0) { updateProgram(*in); return; }
    if (std::strcmp(key, "bank_export") == 0) { exportBank(val); return; }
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
    if (std::strcmp(key, "bank_name") == 0) return putStr(buf, cap, bankNameOf(in->bank));
    if (std::strcmp(key, "bank_list") == 0) {
        int len = putStr(buf, cap, "[");
        for (int b = 0; len >= 0 && b < numBanks(); ++b) {
            char nm[96];
            escapeJson(nm, sizeof nm, bankNameOf(b));
            const int w = putFmt(buf + len, cap - len, "%s{\"index\":%d,\"label\":\"%s (%d)\"}", b ? "," : "", b, nm, bankSize(b));
            len = w < 0 ? -1 : len + w;
        }
        if (len < 0) return -1;
        const int w = putStr(buf + len, cap - len, "]");
        return w < 0 ? -1 : len + w;
    }
    if (std::strcmp(key, "bank_names") == 0) {   // the current bank's program names plus every bank's name and size, for the remote UI
        int len = putFmt(buf, cap, "{\"bank\":%d,\"banks\":[", in->bank);
        for (int b = 0; len >= 0 && b < numBanks(); ++b) {
            char nm[96];
            escapeJson(nm, sizeof nm, bankNameOf(b));
            const int w = putFmt(buf + len, cap - len, "%s{\"name\":\"%s\",\"count\":%d}", b ? "," : "", nm, bankSize(b));
            len = w < 0 ? -1 : len + w;
        }
        if (len < 0) return -1;
        const int w0 = putStr(buf + len, cap - len, "],\"names\":[");
        if (w0 < 0) return -1;
        len += w0;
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
    if (std::strcmp(key, "export_data") == 0) return putStr(buf, cap, g_export);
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
