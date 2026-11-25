// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// tinyv_render - headless TinyV renderer for tests and black-box calibration.
//
//   tinyv_render [patch] [notes] [options] -o out.wav
//
// Patch (default: the init patch = every parameter at its default):
//   --patch FILE [--index N]  .syx / .mid / .fxp / .fxb / TinyV .json (auto-detected), program N of the file (default 0)
//   --syx FILE                alias of --patch
//   --factory N               factory program N (0-31)
//   --set key=value           parameter override in plain units (enum option name or index), repeatable, applied last
// Notes (C4 = MIDI 60; MIDI numbers work too):
//   --note C4 | --chord C4,E4,G4 | --seq "C4@0:0.5,E4@0.5:0.25"   (note@start:duration in seconds)
//   --vel 1..127 (100)  --hold SEC (1.0, --note/--chord)  --tail SEC (1.5, after the last note-off)
//   --cc N=V at time 0 (e.g. --cc 1=64 for mod wheel), repeatable
// Output:
//   --sr HZ (48000)  --bpm BPM (120)  --bits 16|24|32 (24; 32 = IEEE float)  --block N (128)  -q (no stats line)
// Prints one JSON stats line: frames, render time, heap allocations during rendering (must be 0), peak level.
// File I/O happens before and after rendering only; the timed loop is processBlock() and note events.
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

#include "../dsp/TinyVEngine.h"
#include "../presets/FactoryPresets.h"
#include "../presets/VStationImporter.h"

using namespace tinyv;

// ---- heap allocation counter (global operator new replacement) -------------------------------------------------------
static volatile bool g_counting = false;
static volatile long g_allocs = 0;
static void* countedAlloc(std::size_t n)
{
    if (g_counting) g_allocs = g_allocs + 1;
    void* p = std::malloc(n ? n : 1);
    if (!p) std::abort();
    return p;
}
void* operator new(std::size_t n) { return countedAlloc(n); }
void* operator new[](std::size_t n) { return countedAlloc(n); }
void* operator new(std::size_t n, const std::nothrow_t&) noexcept { return countedAlloc(n); }
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept { return countedAlloc(n); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

// ---- static storage (the engine is ~1.3 MB; nothing here touches the heap) --------------------------------------------
static TinyVEngine g_engine(48000.0f);
static TinyVPatch g_patches[512];
static uint8_t g_file[4 << 20];
static constexpr long kMaxFrames = 1L << 22;   // ~87 s at 48 kHz
static float g_L[kMaxFrames];
static float g_R[kMaxFrames];
static uint8_t g_wavBlock[1 << 16];

struct NoteEvent { long frame; int note; bool on; };
static NoteEvent g_events[512];
static int g_numEvents = 0;
struct Override { int id; float value; };
static Override g_overrides[P_COUNT * 2];
static int g_numOverrides = 0;
struct CcEvent { int cc; float value; };
static CcEvent g_ccs[32];
static int g_numCcs = 0;

static int fail(const char* fmt, const char* arg = "")
{
    std::fprintf(stderr, "tinyv_render: ");
    std::fprintf(stderr, fmt, arg);
    std::fprintf(stderr, "\n");
    return 2;
}

// "C4", "C#4", "Db-1", "60" -> MIDI note (C4 = 60), or -1
static int parseNote(const char* s, const char** end)
{
    const char* p = s;
    if ((*p >= '0' && *p <= '9')) {
        char* e;
        long n = std::strtol(p, &e, 10);
        *end = e;
        return (n >= 0 && n <= 127) ? (int)n : -1;
    }
    static const int kBase[7] = {9, 11, 0, 2, 4, 5, 7};   // A B C D E F G
    char c = *p;
    if (c >= 'a' && c <= 'g') c = (char)(c - 32);
    if (c < 'A' || c > 'G') return -1;
    int pc = kBase[c - 'A'];
    ++p;
    if (*p == '#') { ++pc; ++p; }
    else if (*p == 'b') { --pc; ++p; }
    char* e;
    long oct = std::strtol(p, &e, 10);
    if (e == p) return -1;
    *end = e;
    const long n = (oct + 1) * 12 + pc;
    return (n >= 0 && n <= 127) ? (int)n : -1;
}

static bool addEvent(long frame, int note, bool on)
{
    if (g_numEvents >= (int)(sizeof(g_events) / sizeof(g_events[0]))) return false;
    g_events[g_numEvents++] = {frame, note, on};
    return true;
}

static bool parseValue(int id, const char* v, float* out)
{
    const ParamInfo& p = kParams[id];
    char* e;
    const double d = std::strtod(v, &e);
    if (e != v && *e == '\0') { *out = (float)d; return true; }
    auto same = [](const char* a, const char* b) {
        for (; *a && *b; ++a, ++b) {
            const char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
            const char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
            if (ca != cb) return false;
        }
        return *a == *b;
    };
    if (p.type == ParamType::Bool) {
        if (same(v, "on") || same(v, "true")) { *out = 1.0f; return true; }
        if (same(v, "off") || same(v, "false")) { *out = 0.0f; return true; }
    }
    if ((p.type == ParamType::Enum || p.type == ParamType::Bool) && p.options) {
        char name[32];
        for (int i = 0, n = enumOptionCount(id); i < n; ++i) {
            enumOptionName(id, i, name, (int)sizeof(name));
            if (same(name, v)) { *out = (float)i; return true; }
        }
    }
    return false;
}

static long readFile(const char* path)
{
    FILE* f = std::fopen(path, "rb");
    if (!f) return -1;
    const long n = (long)std::fread(g_file, 1, sizeof(g_file), f);
    const bool more = std::fgetc(f) != EOF;
    std::fclose(f);
    return more ? -2 : n;
}

static void put16(uint8_t* p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t* p, uint32_t v) { put16(p, v & 0xFFFF); put16(p + 2, v >> 16); }

static bool writeWav(const char* path, long frames, int sr, int bits)
{
    FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    const int bytesPer = bits / 8;
    const uint32_t dataBytes = (uint32_t)(frames * 2 * bytesPer);
    uint8_t h[44];
    std::memcpy(h, "RIFF", 4); put32(h + 4, 36 + dataBytes); std::memcpy(h + 8, "WAVEfmt ", 8);
    put32(h + 16, 16); put16(h + 20, bits == 32 ? 3 : 1); put16(h + 22, 2); put32(h + 24, (uint32_t)sr);
    put32(h + 28, (uint32_t)(sr * 2 * bytesPer)); put16(h + 32, (uint16_t)(2 * bytesPer)); put16(h + 34, (uint16_t)bits);
    std::memcpy(h + 36, "data", 4); put32(h + 40, dataBytes);
    bool ok = std::fwrite(h, 1, 44, f) == 44;
    size_t n = 0;
    for (long i = 0; i < frames && ok; ++i) {
        for (int ch = 0; ch < 2; ++ch) {
            const float x = ch ? g_R[i] : g_L[i];
            uint8_t* p = g_wavBlock + n;
            if (bits == 32) {
                uint32_t u;
                std::memcpy(&u, &x, 4);
                put32(p, u);
            } else {
                const double full = bits == 24 ? 8388607.0 : 32767.0;
                double c = x < -1.0f ? -1.0 : (x > 1.0f ? 1.0 : (double)x);
                const long v = (long)std::lround(c * full);
                p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
                if (bits == 24) p[2] = (uint8_t)(v >> 16);
            }
            n += (size_t)bytesPer;
        }
        if (n + 8 > sizeof(g_wavBlock) || i + 1 == frames) {
            ok = std::fwrite(g_wavBlock, 1, n, f) == n;
            n = 0;
        }
    }
    return std::fclose(f) == 0 && ok;
}

int main(int argc, char** argv)
{
    const char* patchPath = nullptr;
    const char* outPath = nullptr;
    int index = 0, factory = -1, bits = 24, block = 128, sr = 48000;
    double vel = 100.0, hold = 1.0, tail = 1.5, bpm = 120.0;
    const char* noteSpec = nullptr;
    const char* chordSpec = nullptr;
    const char* seqSpec = nullptr;
    bool quiet = false;

    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];
        const char* v = (i + 1 < argc) ? argv[i + 1] : nullptr;
        auto need = [&](void) { if (!v) { std::fprintf(stderr, "tinyv_render: %s needs a value\n", a); std::exit(2); } ++i; return v; };
        if (!std::strcmp(a, "--patch") || !std::strcmp(a, "--syx")) patchPath = need();
        else if (!std::strcmp(a, "--index")) index = std::atoi(need());
        else if (!std::strcmp(a, "--factory")) factory = std::atoi(need());
        else if (!std::strcmp(a, "--note")) noteSpec = need();
        else if (!std::strcmp(a, "--chord")) chordSpec = need();
        else if (!std::strcmp(a, "--seq")) seqSpec = need();
        else if (!std::strcmp(a, "--vel")) vel = std::atof(need());
        else if (!std::strcmp(a, "--hold")) hold = std::atof(need());
        else if (!std::strcmp(a, "--tail")) tail = std::atof(need());
        else if (!std::strcmp(a, "--sr")) sr = std::atoi(need());
        else if (!std::strcmp(a, "--bpm")) bpm = std::atof(need());
        else if (!std::strcmp(a, "--bits")) bits = std::atoi(need());
        else if (!std::strcmp(a, "--block")) block = std::atoi(need());
        else if (!std::strcmp(a, "-o") || !std::strcmp(a, "--out")) outPath = need();
        else if (!std::strcmp(a, "-q")) quiet = true;
        else if (!std::strcmp(a, "--set") || !std::strcmp(a, "--cc")) {
            const bool isCc = a[2] == 'c';
            const char* s = need();
            const char* eq = std::strchr(s, '=');
            if (!eq) return fail("expected key=value, got '%s'", s);
            if (isCc) {
                if (g_numCcs >= 32) return fail("too many --cc");
                g_ccs[g_numCcs++] = {std::atoi(s), (float)(std::atof(eq + 1) / 127.0)};
                continue;
            }
            const int id = findParamN(s, (size_t)(eq - s));
            if (id < 0) return fail("unknown parameter in '%s'", s);
            float value;
            if (!parseValue(id, eq + 1, &value)) return fail("bad value in '%s'", s);
            if (g_numOverrides >= (int)(sizeof(g_overrides) / sizeof(g_overrides[0]))) return fail("too many --set");
            g_overrides[g_numOverrides++] = {id, value};
        } else if (!std::strcmp(a, "-h") || !std::strcmp(a, "--help")) {
            std::printf("usage: tinyv_render [--patch FILE [--index N] | --factory N] [--set key=value ...]\n"
                        "       [--note C4 | --chord C4,E4,G4 | --seq \"C4@0:0.5,...\"] [--vel V] [--hold S] [--tail S]\n"
                        "       [--cc N=V] [--sr HZ] [--bpm BPM] [--bits 16|24|32] [--block N] [-q] -o out.wav\n");
            return 0;
        } else return fail("unknown option '%s' (try --help)", a);
    }
    if (!outPath) return fail("missing -o out.wav%s");
    if (sr < 8000 || sr > 192000) return fail("--sr out of range%s");
    if (bits != 16 && bits != 24 && bits != 32) return fail("--bits must be 16, 24 or 32%s");
    if (block < 1 || block > 4096) return fail("--block out of range%s");
    if (vel < 1 || vel > 127) return fail("--vel must be 1..127%s");

    // ---- patch
    TinyVPatch patch;
    patch.setDefaults();
    if (patchPath) {
        const long n = readFile(patchPath);
        if (n == -1) return fail("cannot read '%s'", patchPath);
        if (n == -2) return fail("'%s' is larger than 4 MB", patchPath);
        const char* base = patchPath;
        for (const char* p = patchPath; *p; ++p) if (*p == '/' || *p == '\\') base = p + 1;
        char hint[kPatchNameLen + 1];
        std::snprintf(hint, sizeof(hint), "%s", base);
        if (char* dot = std::strrchr(hint, '.')) *dot = '\0';
        const ImportResult r = VStationImporter::importAny(g_file, (size_t)n, g_patches, 512, hint);
        if (r.count <= 0) return fail("import failed: %s", r.message);
        if (index < 0 || index >= r.count) {
            std::fprintf(stderr, "tinyv_render: --index %d out of range (file has %d programs)\n", index, r.count);
            return 2;
        }
        patch = g_patches[index];
        if (r.heuristic && !quiet) std::fprintf(stderr, "tinyv_render: note: %s import is heuristic (approximate mapping)\n",
                                                VStationImporter::formatName(r.format));
    } else if (factory >= 0) {
        if (factory >= kFactoryPresetCount) return fail("--factory out of range%s");
        buildFactoryPreset(factory, patch);
    }

    // ---- note schedule
    const double framesPerSec = (double)sr;
    long lastOff = 0;
    auto schedule = [&](int note, double start, double dur) {
        const long on = (long)std::lround(start * framesPerSec);
        const long off = (long)std::lround((start + dur) * framesPerSec);
        if (!addEvent(on, note, true) || !addEvent(off > on ? off : on + 1, note, false)) return false;
        if (off > lastOff) lastOff = off;
        return true;
    };
    if (seqSpec) {
        const char* p = seqSpec;
        while (*p) {
            const char* e;
            const int note = parseNote(p, &e);
            if (note < 0 || *e != '@') return fail("bad --seq item near '%s' (want NOTE@start:dur)", p);
            char* e2;
            const double start = std::strtod(e + 1, &e2);
            if (*e2 != ':') return fail("bad --seq item near '%s' (want NOTE@start:dur)", p);
            const char* e3 = e2 + 1;
            char* e4;
            const double dur = std::strtod(e3, &e4);
            if (e4 == e3 || start < 0 || dur <= 0) return fail("bad --seq timing near '%s'", p);
            if (!schedule(note, start, dur)) return fail("too many notes%s");
            p = e4;
            if (*p == ',') ++p;
            else if (*p) return fail("bad --seq separator near '%s'", p);
        }
    } else {
        const char* spec = chordSpec ? chordSpec : (noteSpec ? noteSpec : "C4");
        const char* p = spec;
        while (*p) {
            const char* e;
            const int note = parseNote(p, &e);
            if (note < 0) return fail("bad note near '%s'", p);
            if (!schedule(note, 0.0, hold)) return fail("too many notes%s");
            p = e;
            if (*p == ',') ++p;
            else if (*p) return fail("bad note separator near '%s'", p);
        }
    }
    // stable sort by frame, note-offs first at equal frames (simple insertion sort; tiny lists)
    for (int i = 1; i < g_numEvents; ++i) {
        const NoteEvent e = g_events[i];
        int j = i - 1;
        while (j >= 0 && (g_events[j].frame > e.frame || (g_events[j].frame == e.frame && g_events[j].on && !e.on))) {
            g_events[j + 1] = g_events[j];
            --j;
        }
        g_events[j + 1] = e;
    }
    long total = lastOff + (long)std::lround(tail * framesPerSec);
    if (total > kMaxFrames) return fail("render too long (max ~87 s at 48 kHz)%s");

    // ---- engine setup
    g_engine.setSampleRate((float)sr);
    g_engine.loadPatch(patch);
    for (int i = 0; i < g_numOverrides; ++i) g_engine.setParameterValue(g_overrides[i].id, g_overrides[i].value);
    g_engine.setParameterValue(P_TEMPO, (float)bpm);
    for (int i = 0; i < g_numCcs; ++i) g_engine.controlChange(g_ccs[i].cc, g_ccs[i].value);

    // ---- timed render: no I/O, no allocation
    const float velocity = (float)(vel / 127.0);
    g_allocs = 0;
    g_counting = true;
    const auto t0 = std::chrono::steady_clock::now();
    long pos = 0;
    int ev = 0;
    while (pos < total) {
        while (ev < g_numEvents && g_events[ev].frame <= pos) {
            if (g_events[ev].on) g_engine.noteOn(g_events[ev].note, velocity);
            else g_engine.noteOff(g_events[ev].note);
            ++ev;
        }
        long n = block;
        if (pos + n > total) n = total - pos;
        if (ev < g_numEvents && g_events[ev].frame - pos < n) n = g_events[ev].frame - pos;
        g_engine.processBlock(g_L + pos, g_R + pos, (int)n);
        pos += n;
    }
    const auto t1 = std::chrono::steady_clock::now();
    g_counting = false;
    const long allocs = g_allocs;
    const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

    float peak = 0.0f;
    for (long i = 0; i < total; ++i) {
        const float a = std::fabs(g_L[i]) > std::fabs(g_R[i]) ? std::fabs(g_L[i]) : std::fabs(g_R[i]);
        if (a > peak) peak = a;
    }
    if (!writeWav(outPath, total, sr, bits)) return fail("cannot write '%s'", outPath);
    if (!quiet) {
        std::printf("{\"out\":\"");
        for (const char* p = outPath; *p; ++p) {
            if (*p == '\\' || *p == '"') std::putchar('\\');
            std::putchar(*p);
        }
        std::printf("\",\"patch\":\"");
        for (const char* p = g_engine.patchName(); *p; ++p) {
            if (*p == '\\' || *p == '"') std::putchar('\\');
            std::putchar(*p);
        }
        std::printf("\",\"frames\":%ld,\"sr\":%d,\"seconds\":%.3f,\"render_ms\":%.2f,\"realtime_x\":%.1f,"
                    "\"allocs\":%ld,\"peak_dbfs\":%.2f}\n",
                    total, sr, (double)total / sr, ms, ms > 0 ? ((double)total / sr) * 1000.0 / ms : 0.0, allocs,
                    peak > 0 ? 20.0 * std::log10((double)peak) : -999.0);
    }
    if (allocs != 0) {
        std::fprintf(stderr, "tinyv_render: FAIL: %ld heap allocations during rendering\n", allocs);
        return 1;
    }
    return 0;
}
