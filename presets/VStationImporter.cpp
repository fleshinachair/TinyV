// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV - K-Station / V-Station importer (SysEx, MIDI files, FXP/FXB) - see VStationImporter.h.
//
// Program block byte offsets and packed bit fields follow the K-Station manual's "PROGRAM DATA BLOCK" table.
// "Signed" bytes store -64..+63 as 0..127 (64 = zero), per the manual's *** convention.
// Filter cutoff/resonance/overdrive, envelope times and unison detune use knob maps measured by black-box audio
// comparison (KStationMaps.h); tempo-sync values follow the manual's tables. Remaining units the manual does not define
// are approximated: imported patches are a close starting point, not a bit-exact emulation.
#include "VStationImporter.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "KStationMaps.h"
#include "PatchJson.h"

namespace tinyv {

namespace {

inline int sgn(uint8_t v) { return static_cast<int>(v & 0x7F) - 64; }
inline float u7(uint8_t v) { return static_cast<float>(v & 0x7F) / 127.0f; }
// Measured K-Station knob maps (KStationMaps.h) where the knob law differs from TinyV's normalised range.
inline float km(const float (&map)[128], uint8_t v) { return map[v & 0x7F]; }
inline float s64(uint8_t v) { const float s = static_cast<float>(sgn(v)) / 64.0f; return s < -1.0f ? -1.0f : (s > 1.0f ? 1.0f : s); }
inline float spos(uint8_t v) { const float s = static_cast<float>(sgn(v)) / 63.0f; return s < 0.0f ? 0.0f : (s > 1.0f ? 1.0f : s); }

inline uint32_t be32(const uint8_t* p)
{
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) | (static_cast<uint32_t>(p[2]) << 8) | p[3];
}

inline float beFloat(const uint8_t* p)
{
    const uint32_t u = be32(p);
    float f;
    std::memcpy(&f, &u, sizeof f);
    return f;
}

// Byte offsets holding signed (64 = zero) parameters, used to tell the nibble order of a dump apart.
const uint8_t kSignedOffsets[] = { 4, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30,
                                   31, 32, 33, 34, 35, 36, 48, 49, 50, 51, 52, 53, 54, 55, 57, 58, 61, 66, 81, 82, 83, 92, 98,
                                   108, 111, 114, 117 };

// 0 = high nibble first, 1 = low nibble first.
int nibbleOrder(const uint8_t* d)
{
    int badHi = 0, badLo = 0;
    for (int i = 0; i < 128; ++i) {
        const uint8_t a = d[2 * i], b = d[2 * i + 1];
        if (a > 7 || b > 15) ++badHi;
        if (b > 7 || a > 15) ++badLo;
    }
    if (badHi == 0 && badLo > 0) return 0;
    if (badLo == 0 && badHi > 0) return 1;
    if (badHi == 0 && badLo == 0) {   // every nibble <= 7: count "zero" (64) values at signed positions in each reading
        int zHi = 0, zLo = 0;
        for (uint8_t off : kSignedOffsets) {
            const uint8_t a = d[2 * off], b = d[2 * off + 1];
            zHi += ((a << 4) | b) == 64;
            zLo += ((b << 4) | a) == 64;
        }
        return zLo > zHi ? 1 : 0;
    }
    return badHi <= badLo ? 0 : 1;
}

bool printableName(const char* s, int n)
{
    int printable = 0;
    for (int i = 0; i < n; ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c == 0) break;
        if (c < 32 || c > 126) return false;
        if (c != ' ') ++printable;
    }
    return printable >= 2;
}

// Optional 16-character name appended after the program data (nibble pairs or raw ASCII).
void extraName(const uint8_t* ex, size_t n, int order, char* name)
{
    name[0] = 0;
    char tmp[kPatchNameLen + 1] = { 0 };
    if (n >= 32) {
        for (int i = 0; i < kPatchNameLen; ++i) {
            const uint8_t a = ex[2 * i], b = ex[2 * i + 1];
            tmp[i] = static_cast<char>(order == 0 ? ((a << 4) | b) : ((b << 4) | a));
        }
        if (printableName(tmp, kPatchNameLen)) { std::memcpy(name, tmp, sizeof tmp); return; }
    }
    if (n >= 16) {
        for (int i = 0; i < kPatchNameLen; ++i) tmp[i] = static_cast<char>(ex[i]);
        if (printableName(tmp, kPatchNameLen)) std::memcpy(name, tmp, sizeof tmp);
    }
}

// "hint suffix", shortening the hint so the suffix always fits in 16 characters.
void makeName(TinyVPatch& p, const char* hint, const char* suffix)
{
    char buf[64];
    const char* h = (hint && hint[0]) ? hint : "V-Station";
    const int sl = suffix ? static_cast<int>(std::strlen(suffix)) : 0;
    int room = kPatchNameLen - (sl ? sl + 1 : 0);
    if (room < 1) room = 1;
    std::snprintf(buf, sizeof buf, "%.*s%s%s", room, h, sl ? " " : "", sl ? suffix : "");
    p.setName(buf);
}

// The K-Station's tempo-sync values, in MIDI clocks (24 per quarter note), as listed in its manual. A SysEx sync byte
// 1..34 indexes this table (the delay stops at 19, the arpeggiator uses 0..15 without an "off" entry).
constexpr int kKsSyncClocks[34] = { 2,   3,   4,   6,   8,   9,   12,  16,  18,  24,  32,  36,  48,  64,  72,  96,  128,
                                    144, 192, 256, 288, 320, 384, 432, 448, 480, 512, 576, 672, 720, 768, 864, 1008, 1152 };

// Sync byte -> TinyV sync enum (0 = off): the division closest in length; TinyV has fewer long ones.
int mapSync(int v, int srcMax)
{
    if (v <= 0) return 0;
    if (v > srcMax) v = srcMax;
    const float beats = static_cast<float>(kKsSyncClocks[v - 1]) / 24.0f;
    int best = 0;
    for (int i = 1; i < kNumSyncDivs; ++i)
        if (std::fabs(std::log(kSyncDivBeats[i] / beats)) < std::fabs(std::log(kSyncDivBeats[best] / beats))) best = i;
    return 1 + best;
}

// Shared sink for every container: collects decoded blocks into the output array and names them.
struct Collector {
    TinyVPatch* out;
    int maxOut;
    const char* hint;
    ImportResult res;
    int autoNamed = 0;     // patches named "<hint> <n>" because the source gave no better name
    int firstAuto = -1;

    void addBlock(const uint8_t* block, const char* name, int bank, int program, int type)
    {
        if (res.count >= maxOut) { res.truncated = true; return; }
        TinyVPatch& p = out[res.count];
        VStationImporter::decodeProgramBlock(block, p);
        char suffix[16];
        if (name && name[0]) {
            p.setName(name);
        } else if (type == 1 || type == 2) {
            std::snprintf(suffix, sizeof suffix, "%d-%02d", bank, program % 100);
            makeName(p, hint, suffix);
        } else {
            std::snprintf(suffix, sizeof suffix, "%d", res.count + 1);
            makeName(p, hint, suffix);
            if (firstAuto < 0) firstAuto = res.count;
            ++autoNamed;
        }
        ++res.count;
    }

    // One complete F0..F7 message. Non-Novation messages are ignored silently.
    void addMessage(const uint8_t* msg, size_t len, const char* fallbackName = nullptr)
    {
        uint8_t blocks[2][VStationImporter::kBlockSize];
        char names[2][kPatchNameLen + 1];
        int bank = 0, prog = 0, type = 0;
        const int n = VStationImporter::decodeSysExMessage(msg, len, blocks, names, &bank, &prog, &type);
        if (n == 0) {
            if (len > 8 && msg[1] == 0x00 && msg[2] == 0x20 && msg[3] == 0x29 && (msg[5] == 0x41 || msg[5] == 0x42) && msg[7] <= 2)
                ++res.skipped;   // a Novation program message we could not decode (truncated?)
            return;
        }
        for (int k = 0; k < n; ++k) {
            const char* nm = names[k][0] ? names[k] : ((fallbackName && fallbackName[0] && n == 1 && type == 0) ? fallbackName : nullptr);
            addBlock(blocks[k], nm, bank, prog + k, type);
        }
    }

    // Every F0 .. F7 run inside a byte buffer.
    void scanSysEx(const uint8_t* d, size_t len, const char* fallbackName = nullptr)
    {
        size_t i = 0;
        while (i < len) {
            if (d[i] != 0xF0) { ++i; continue; }
            size_t j = i + 1;
            while (j < len && d[j] != 0xF7 && d[j] != 0xF0) ++j;
            if (j >= len) break;
            if (d[j] == 0xF0) { i = j; continue; }   // unterminated message: resynchronise
            addMessage(d + i, j - i + 1, fallbackName);
            i = j + 1;
        }
    }

    ImportResult finish(ImportFormat f)
    {
        if (res.count == 1 && autoNamed == 1 && firstAuto == 0 && hint && hint[0]) out[0].setName(hint);
        res.format = f;
        std::snprintf(res.message, sizeof res.message, "%s: %d patch%s%s%s%s", VStationImporter::formatName(f), res.count,
                      res.count == 1 ? "" : "es", res.skipped ? ", some data skipped" : "",
                      res.truncated ? ", bank full" : "", res.heuristic ? " (approximate mapping)" : "");
        return res;
    }
};

bool readVarLen(const uint8_t* d, size_t end, size_t& pos, uint32_t& v)
{
    v = 0;
    for (int i = 0; i < 4; ++i) {
        if (pos >= end) return false;
        const uint8_t b = d[pos++];
        v = (v << 7) | (b & 0x7Fu);
        if (!(b & 0x80)) return true;
    }
    return false;
}

void importVst(Collector& c, const uint8_t* d, size_t len, int depth);

// Opaque plug-in chunk: embedded SysEx first, then raw 128-byte program blocks (heuristic).
void importChunk(Collector& c, const uint8_t* chunk, size_t size, int programs, const char* prgName)
{
    const int before = c.res.count;
    c.scanSysEx(chunk, size, prgName);
    if (c.res.count > before) {
        // A single-program FXP names its program: that beats the generic "<file> <bank>-<program>" of the dump inside.
        if (c.res.count - before == 1 && prgName && prgName[0]) c.out[before].setName(prgName);
        return;
    }

    if (programs < 1) programs = 1;
    if (size < static_cast<size_t>(programs) * VStationImporter::kBlockSize) { ++c.res.skipped; return; }
    const size_t stride = size / static_cast<size_t>(programs);
    for (int p = 0; p < programs; ++p) {
        const uint8_t* b = chunk + static_cast<size_t>(p) * stride;
        bool sevenBit = true;
        for (int i = 0; i < VStationImporter::kBlockSize; ++i) sevenBit = sevenBit && b[i] < 0x80;
        if (!sevenBit) { ++c.res.skipped; continue; }
        // Look for a printable name in the bytes after the block.
        char name[kPatchNameLen + 1] = { 0 };
        for (size_t s = VStationImporter::kBlockSize; s + 4 <= stride && !name[0]; ++s) {
            int run = 0;
            while (s + static_cast<size_t>(run) < stride && run < kPatchNameLen && b[s + run] >= 32 && b[s + run] < 127) ++run;
            if (run >= 4) { std::memcpy(name, b + s, static_cast<size_t>(run)); name[run] = 0; }
        }
        c.addBlock(b, name[0] ? name : (programs == 1 ? prgName : nullptr), 0, p, 0);
        c.res.heuristic = true;
    }
}

void importVst(Collector& c, const uint8_t* d, size_t len, int depth)
{
    if (len < 60 || std::memcmp(d, "CcnK", 4) != 0 || depth > 2) { ++c.res.skipped; return; }
    const uint8_t* magic = d + 8;
    char prgName[29] = { 0 };

    if (std::memcmp(magic, "FxCk", 4) == 0 || std::memcmp(magic, "FPCh", 4) == 0) {
        std::memcpy(prgName, d + 28, 28);
        if (std::memcmp(magic, "FxCk", 4) == 0) {
            const uint32_t numParams = be32(d + 24);
            if (numParams < static_cast<uint32_t>(VStationImporter::kBlockSize) || 56 + 4 * static_cast<size_t>(VStationImporter::kBlockSize) > len) {
                ++c.res.skipped;
                return;
            }
            // Parameter-style program: assume the first 128 parameters follow the program block order (undocumented).
            uint8_t block[VStationImporter::kBlockSize];
            for (int i = 0; i < VStationImporter::kBlockSize; ++i) {
                float f = beFloat(d + 56 + 4 * i);
                if (!(f >= 0.0f)) f = 0.0f;
                if (f > 1.0f) f = 1.0f;
                block[i] = static_cast<uint8_t>(std::lround(f * 127.0f));
            }
            c.addBlock(block, printableName(prgName, 28) ? prgName : nullptr, 0, 0, 0);
            c.res.heuristic = true;
            return;
        }
        const size_t size = be32(d + 56);
        importChunk(c, d + 60, size < len - 60 ? size : len - 60, 1, printableName(prgName, 28) ? prgName : nullptr);
        return;
    }

    if (std::memcmp(magic, "FxBk", 4) == 0) {
        const uint32_t numPrograms = be32(d + 24);
        size_t off = 156;
        for (uint32_t p = 0; p < numPrograms && off + 60 <= len; ++p) {
            if (std::memcmp(d + off, "CcnK", 4) != 0) { ++c.res.skipped; break; }
            size_t progLen = 8 + static_cast<size_t>(be32(d + off + 4));
            if (progLen < 60 || off + progLen > len) progLen = len - off;
            importVst(c, d + off, progLen, depth + 1);
            off += progLen;
        }
        return;
    }

    if (std::memcmp(magic, "FBCh", 4) == 0) {
        if (len < 160) { ++c.res.skipped; return; }
        const int numPrograms = static_cast<int>(be32(d + 24));
        const size_t size = be32(d + 156);
        importChunk(c, d + 160, size < len - 160 ? size : len - 160, numPrograms > 0 && numPrograms <= 1024 ? numPrograms : 1, nullptr);
        return;
    }
    ++c.res.skipped;
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------------
const char* VStationImporter::formatName(ImportFormat f)
{
    switch (f) {
    case ImportFormat::SysEx: return "SysEx";
    case ImportFormat::MidiFile: return "MIDI file";
    case ImportFormat::Fxp: return "FXP";
    case ImportFormat::Fxb: return "FXB";
    case ImportFormat::Json: return "JSON";
    default: return "Unknown";
    }
}

ImportFormat VStationImporter::detect(const uint8_t* d, size_t len)
{
    if (!d || len < 4) return ImportFormat::Unknown;
    if (len >= 12 && std::memcmp(d, "CcnK", 4) == 0) {
        if (std::memcmp(d + 8, "FxBk", 4) == 0 || std::memcmp(d + 8, "FBCh", 4) == 0) return ImportFormat::Fxb;
        return ImportFormat::Fxp;
    }
    if (std::memcmp(d, "MThd", 4) == 0) return ImportFormat::MidiFile;
    size_t i = 0;
    if (len >= 3 && d[0] == 0xEF && d[1] == 0xBB && d[2] == 0xBF) i = 3;   // UTF-8 BOM
    while (i < len && (d[i] == ' ' || d[i] == '\t' || d[i] == '\r' || d[i] == '\n')) ++i;
    if (i < len && (d[i] == '{' || d[i] == '[')) return ImportFormat::Json;
    for (size_t k = 0; k + 4 <= len; ++k)
        if (d[k] == 0xF0 && d[k + 1] == 0x00 && d[k + 2] == 0x20 && d[k + 3] == 0x29) return ImportFormat::SysEx;
    return ImportFormat::Unknown;
}

int VStationImporter::decodeSysExMessage(const uint8_t* msg, size_t len, uint8_t blocks[2][kBlockSize], char names[2][kPatchNameLen + 1],
                                         int* bankOut, int* programOut, int* typeOut)
{
    names[0][0] = names[1][0] = 0;
    if (!msg || len < 15 || msg[0] != 0xF0 || msg[len - 1] != 0xF7) return 0;
    if (msg[1] != 0x00 || msg[2] != 0x20 || msg[3] != 0x29 || msg[4] != 0x01) return 0;
    if (msg[5] != 0x41 && msg[5] != 0x42) return 0;   // K-Station / V-Station; X-Station accepted leniently
    const int type = msg[7];
    if (type > 2) return 0;                            // global dumps and requests carry no program
    if (bankOut) *bankOut = msg[11];
    if (programOut) *programOut = msg[12];
    if (typeOut) *typeOut = type;

    const uint8_t* data = msg + 13;
    const size_t dataLen = len - 14;
    const int progs = type == 2 ? 2 : 1;
    const size_t per = dataLen / static_cast<size_t>(progs);
    int got = 0;
    for (int k = 0; k < progs; ++k) {
        const uint8_t* d = data + static_cast<size_t>(k) * per;
        if (per >= 2 * kBlockSize) {
            const int order = nibbleOrder(d);
            for (int i = 0; i < kBlockSize; ++i) {
                const uint8_t a = d[2 * i] & 0x0F, b = d[2 * i + 1] & 0x0F;
                blocks[k][i] = static_cast<uint8_t>((order == 0 ? ((a << 4) | b) : ((b << 4) | a)) & 0x7F);
            }
            extraName(d + 2 * kBlockSize, per - 2 * kBlockSize, order, names[k]);
        } else if (per >= kBlockSize) {
            for (int i = 0; i < kBlockSize; ++i) blocks[k][i] = d[i] & 0x7F;
            extraName(d + kBlockSize, per - kBlockSize, 0, names[k]);
        } else {
            break;
        }
        ++got;
    }
    return got;
}

int VStationImporter::encodeProgramDump(const uint8_t block[kBlockSize], uint8_t bank, uint8_t program, uint8_t* out, int cap)
{
    const int total = 13 + 2 * kBlockSize + 1;
    if (!out || cap < total) return -1;
    const uint8_t hdr[13] = { 0xF0, 0x00, 0x20, 0x29, 0x01, 0x41, 0x7F, 0x01, 0x00, 0x08, 0x00, bank, program };
    std::memcpy(out, hdr, sizeof hdr);
    for (int i = 0; i < kBlockSize; ++i) {
        out[13 + 2 * i] = static_cast<uint8_t>((block[i] >> 4) & 0x07);
        out[13 + 2 * i + 1] = static_cast<uint8_t>(block[i] & 0x0F);
    }
    out[total - 1] = 0xF7;
    return total;
}

// ---- the parameter map -------------------------------------------------------------------------------------------------
void VStationImporter::decodeProgramBlock(const uint8_t b[kBlockSize], TinyVPatch& p)
{
    char keepName[kPatchNameLen + 1];
    std::memcpy(keepName, p.name, sizeof keepName);
    p.setDefaults();
    std::memcpy(p.name, keepName, sizeof keepName);
    p.name[kPatchNameLen] = 0;

    // 0: unison count (bits 0-2: 0 = off, 1..7 = 2..8 voices) / voice mode (bits 3-4) / filter slope (bit 5)
    const int uni = b[0] & 7;
    const int pmode = (b[0] >> 3) & 3;
    p.set(P_UNISON, uni == 0 ? 1.0f : static_cast<float>(uni + 1));
    p.set(P_VOICE_MODE, pmode >= 2 ? VM_POLY : VM_MONO);
    p.set(P_GLIDE_AUTO, pmode == 1 ? 1.0f : 0.0f);
    p.set(P_FILTER_SLOPE, (b[0] >> 5) & 1);
    p.set(P_FILTER_TYPE, FT_LP);
    p.set(P_UNI_DETUNE, km(kKsUniDetune, b[1]));
    p.set(P_UNI_SPREAD, 0.0f);                        // K-Station unison is mono (measured)
    p.set(P_DRIFT, 0.0f);                             // the K-Station's pitch does not wander
    p.set(P_RAND_DETUNE, u7(b[2]));                   // "individual oscillator random detune": fixed offsets, linear
    p.set(P_GLIDE, km(kKsGlide, b[3]));
    // 5: osc waveforms (2 bits each: sine, tri, saw, square) / portamento mode (bit 6: 0 exp, 1 linear)
    for (int k = 0; k < 3; ++k) p.set(P_OSC1_WAVE + 9 * k, static_cast<float>((b[5] >> (2 * k)) & 3));
    p.set(P_GLIDE_MODE, (b[5] >> 6) & 1);
    // 6: osc octaves (2 bits each: -1, 0, 1, 2) / osc 1>2 sync (bit 6)
    for (int k = 0; k < 3; ++k) p.set(P_OSC1_OCT + 9 * k, static_cast<float>(((b[6] >> (2 * k)) & 3) - 1));
    p.set(P_SYNC, (b[6] >> 6) & 1);

    // 7..30: per-oscillator blocks of 8 bytes
    for (int k = 0; k < 3; ++k) {
        const uint8_t* o = b + 7 + 8 * k;
        const int base = P_OSC1_WAVE + 9 * k;
        p.set(base + 2, static_cast<float>(sgn(o[0])));                 // semitone -12..+12
        p.set(base + 3, static_cast<float>(sgn(o[1])));                 // cents -50..+50
        p.set(base + 4, static_cast<float>(o[5] & 0x7F) / 128.0f);      // pulse width: duty = knob / 128
        p.set(base + 5, s64(o[6]));                                     // LFO2 -> PWM (duty +-knob offset / 128)
        p.set(base + 6, s64(o[7]));                                     // mod env -> PWM (duty +knob offset / 64)
        p.set(base + 7, km(kKsDepthPitch, o[3]));                       // LFO1 -> pitch
        p.set(base + 8, km(kKsDepthPitch, o[4]));                       // mod env -> pitch
    }
    // Bend wheel amount (osc 1), taken as semitones (assumption: the manual gives no unit).
    {
        const int bend = sgn(b[9]);
        p.set(P_BEND_RANGE, static_cast<float>(bend < 0 ? -bend : bend));
    }
    p.set(P_WHEEL_VIB, spos(b[34]));                                    // mod wheel -> LFO1 pitch depth

    // 37..41: mixer
    p.set(P_OSC1_LEVEL, u7(b[37]));
    p.set(P_OSC2_LEVEL, u7(b[38]));
    p.set(P_OSC3_LEVEL, u7(b[39]));
    p.set(P_NOISE_LEVEL, u7(b[40]));
    p.set(P_RING_LEVEL, u7(b[41]));

    // 43..55: filter
    p.set(P_DRIVE, km(kKsDrive, b[43]));
    p.set(P_RESONANCE, km(kKsResonance, b[44]));
    p.set(P_CUTOFF, km(((b[0] >> 5) & 1) ? kKsCutoff24 : kKsCutoff12, b[46]));
    p.set(P_KEY_TRACK, u7(b[47]));
    p.set(P_WHEEL_CUTOFF, s64(b[48]));
    p.set(P_FILTER_LFO, km(kKsDepthFilter, b[51]));
    p.set(P_FILTER_ENV, km(kKsDepthFilter, b[52]));

    // 56..60: FM level, FM envelope depth, FM envelope velocity / attack / decay. An envelope depth offset of d adds what
    // a level of 2d gives on its own (measured), hence the factor 2 against TinyV's fm_env (same squared law).
    p.set(P_FM_AMOUNT, u7(b[56]));
    {
        const float d = 2.0f * static_cast<float>(sgn(b[57])) / 127.0f;
        p.set(P_FM_ENV, d < -1.0f ? -1.0f : (d > 1.0f ? 1.0f : d));
    }
    p.set(P_FM_VEL, s64(b[58]));
    p.set(P_FM_ATTACK, km(kKsAttack, b[59]));
    p.set(P_FM_DECAY, km(kKsDecay, b[60]));

    // 61..70: envelopes
    p.set(P_ENV1_VEL, s64(b[61]));                    // signed: below 64 soft notes play louder
    p.set(P_ENV1_ATTACK, km(kKsAttack, b[62]));
    p.set(P_ENV1_DECAY, km(kKsDecay, b[63]));
    p.set(P_ENV1_SUSTAIN, u7(b[64]));
    p.set(P_ENV1_RELEASE, km(kKsRelease, b[65]));
    p.set(P_ENV2_VEL, s64(b[66]));                    // scales the mod envelope (no static velocity -> cutoff)
    p.set(P_FILTER_VEL, 0.0f);
    p.set(P_ENV2_ATTACK, km(kKsAttack, b[67]));
    p.set(P_ENV2_DECAY, km(kKsDecay, b[68]));
    p.set(P_ENV2_SUSTAIN, u7(b[69]));
    p.set(P_ENV2_RELEASE, km(kKsRelease, b[70]));

    // 72..79: LFOs. 78: LFO waves (bits 2-3 / 4-5: tri, saw, square, s/h). 79: keysync bits 1 / 4.
    for (int i = 0; i < 2; ++i) {
        const int base = P_LFO1_WAVE + 5 * i;
        p.set(base + 1, km(kKsLfoRate, b[72 + 3 * i]));
        p.set(base + 2, static_cast<float>(mapSync(b[73 + 3 * i] & 0x7F, 34)));
        p.set(base + 4, km(kKsLfoDelay, b[74 + 3 * i]));
        p.set(base + 0, static_cast<float>(((b[78] >> (2 + 2 * i)) & 3) + 1));   // tri..s/h -> TinyV Tri..S&H
        p.set(base + 3, (b[79] >> (1 + 3 * i)) & 1);
    }
    // 80: envelope trigger modes (bit 0 amp, bit 1 mod: 0 single, 1 multi) / osc keysync phase (bits 3-6, 0 = free)
    p.set(P_ENV1_TRIGGER, b[80] & 1);
    p.set(P_ENV2_TRIGGER, (b[80] >> 1) & 1);
    p.set(P_OSC_RESET, static_cast<float>((b[80] >> 3) & 15));   // 0 free running, 1..15 = 0 .. 336 degrees

    // 84..88: arpeggiator (84: tempo, left to the host; 85: sync 0..15 = 1/32T .. 1 bar; 86: gate; 87: mode;
    // 88: octaves / on / key sync / latch - TinyV always restarts on the first key and has no latch)
    p.set(P_ARP_RATE, static_cast<float>(mapSync((b[85] & 15) + 1, 16) - 1));
    {   // gate measured on a K-Station: about 5 % of the step + 0.95 % per knob step, tied from 100 up
        const int g = b[86] & 0x7F;
        p.set(P_ARP_GATE, g >= 100 ? 1.0f : 0.05f + 0.0095f * static_cast<float>(g));
        static const uint8_t kMode[7] = { AM_UP, AM_DOWN, AM_UPDOWN, AM_UPDOWN2, AM_PLAYED, AM_RANDOM, AM_CHORD };
        p.set(P_ARP_MODE, kMode[(b[87] & 0x7F) > 6 ? 0 : (b[87] & 0x7F)]);
    }
    p.set(P_ARP_OCTAVES, static_cast<float>((b[88] & 3) + 1));
    p.set(P_ARP_ON, (b[88] >> 2) & 1);

    // 92: EQ level (0 = LP .. 64 = flat .. 127 = HP), approximated with the two shelves
    {
        const int eq = sgn(b[92]);
        p.set(P_EQ_HIGH, eq < 0 ? static_cast<float>(eq) / 64.0f * 12.0f : 0.0f);
        p.set(P_EQ_LOW, eq > 0 ? -static_cast<float>(eq) / 63.0f * 12.0f : 0.0f);
    }
    // Distortion (97 level, 99 compensation). Measured on a K-Station with a sine: soft symmetric clipping; the drive is
    // matched on THD to TinyV's soft type; the K's output level rises with drive (less with more compensation) while
    // TinyV's compensates itself, so the difference goes into the volume (all later effects are linear).
    float distVolDb = 0.0f;
    {
        static constexpr float kKnob[6] = { 0, 16, 32, 64, 96, 127 };
        static constexpr float kAmount[6] = { 0.0f, 0.108f, 0.164f, 0.286f, 0.643f, 1.0f };
        static constexpr float kKGainDb[6] = { 0.0f, 1.4f, 5.3f, 12.6f, 17.4f, 18.1f };    // at compensation 0
        static constexpr float kTGainDb[6] = { 0.0f, 0.5f, 1.35f, 2.45f, -1.8f, -5.3f };   // TinyV soft, at kAmount
        static constexpr float kComp[5] = { 0, 32, 64, 100, 127 };
        static constexpr float kCompKeep[5] = { 1.0f, 0.82f, 0.64f, 0.37f, 0.0f };
        auto interp = [](const float* xs, const float* ys, int n, float x) {
            if (x <= xs[0]) return ys[0];
            for (int i = 1; i < n; ++i)
                if (x <= xs[i]) return ys[i - 1] + (ys[i] - ys[i - 1]) * (x - xs[i - 1]) / (xs[i] - xs[i - 1]);
            return ys[n - 1];
        };
        const float v = static_cast<float>(b[97] & 0x7F), c = static_cast<float>(b[99] & 0x7F);
        p.set(P_DIST_AMOUNT, interp(kKnob, kAmount, 6, v));
        p.set(P_DIST_TYPE, 0.0f);
        p.set(P_DIST_TONE, 1.0f);
        distVolDb = interp(kKnob, kKGainDb, 6, v) * interp(kComp, kCompKeep, 5, c) - interp(kKnob, kTGainDb, 6, v);
    }

    // 100..106: delay (103: sync 0..19 = non-sync, 1/32T .. 2 bars; 105: stereo width; 106: L/R ratio, assumed to
    // follow the front-panel order 1/1, 4/3, 3/4, 3/2, 2/3, 2/1, 1/2, 3/1, 1/3, 4/1, 1/4, 1/Off).
    // Measured: echo level = send / 127 of the dry signal, time 5.33 ms per step, each repeat = feedback / 127, no damping.
    p.set(P_DELAY_MIX, u7(b[100]));
    {
        const float sec = 0.00533f * static_cast<float>(b[102] & 0x7F);       // TinyV: 5 ms + x^2 * 1.995 s
        const float x2 = (sec - 0.005f) / 1.995f;
        p.set(P_DELAY_TIME, x2 > 0.0f ? std::sqrt(x2) : 0.0f);
    }
    p.set(P_DELAY_SYNC, static_cast<float>(mapSync(b[103] & 0x7F, 19)));
    {
        const float fb = u7(b[104]) / 0.95f;                                  // TinyV feedback tops out at 0.95
        p.set(P_DELAY_FEEDBACK, fb > 1.0f ? 1.0f : fb);
    }
    p.set(P_DELAY_PINGPONG, 0.0f);
    p.set(P_DELAY_DAMP, 0.0f);
    p.set(P_DELAY_WIDTH, u7(b[105]));
    p.set(P_DELAY_RATIO, static_cast<float>((b[106] & 0x7F) > 11 ? 0 : (b[106] & 0x7F)));

    // 107..109: reverb (type: 121 bits 0-2). Measured on a K-Station: wet level = send / 127; decay time set by the
    // decay knob (large hall curve below) scaled per type. TinyV: RT60 = 0.4 + 7.6 size^2 s.
    p.set(P_REVERB_MIX, u7(b[107]));
    {
        static constexpr float kHallRt[5] = { 0.78f, 1.16f, 1.82f, 2.98f, 6.45f };   // decay 0, 32, 64, 96, 127
        static constexpr float kTypeScale[6] = { 0.225f, 0.296f, 0.464f, 0.61f, 1.0f, 1.685f };   // echo chamber .. grand hall
        const float fd = static_cast<float>(b[109] & 0x7F) / 32.0f;
        const int id = fd >= 3.0f ? 3 : static_cast<int>(fd);
        const float frac = (fd >= 3.0f ? (fd - 3.0f) * 32.0f / 31.0f : fd - static_cast<float>(id));
        const float rt = std::exp(std::log(kHallRt[id]) + (std::log(kHallRt[id + 1]) - std::log(kHallRt[id])) * frac)
                         * kTypeScale[(b[121] & 7) > 5 ? 4 : (b[121] & 7)];
        const float s2 = (rt - 0.4f) / 7.6f;
        p.set(P_REVERB_SIZE, s2 > 0.0f ? (s2 < 1.0f ? std::sqrt(s2) : 1.0f) : 0.0f);
    }
    p.set(P_REVERB_DAMP, 0.0f);

    // 110..116 + 121 bit 3: chorus / phaser
    const bool phaser = (b[121] >> 3) & 1;
    p.set(P_MOD_MODE, (b[110] & 0x7F) > 0 ? (phaser ? MM_PHASER : MM_CHORUS) : MM_OFF);
    // Chorus send matched on the overall level (measured: send 127 adds +1.7 dB on a saw; TinyV's mix law differs).
    // Phaser send / depth are still proportional approximations.
    p.set(P_MOD_MIX, phaser ? u7(b[110]) : 0.71f * std::pow(u7(b[110]), 1.8f));
    p.set(P_MOD_RATE, km(kKsModRate, b[112]));
    p.set(P_MOD_FEEDBACK, std::fabs(s64(b[114])));
    p.set(P_MOD_DEPTH, phaser ? u7(b[115]) : km(kKsModDepth, b[115]));

    // 117..120: pan and pan modulation
    p.set(P_PAN, s64(b[117]));
    {   // measured: 0.16 / 1.43 / 3.97 / 7.77 Hz at 16 / 48 / 80 / 112; TinyV rate = 0.05 * 200^x Hz
        static constexpr float kKnob[6] = { 0, 16, 48, 80, 112, 127 };
        static constexpr float kRate[6] = { 0.013f, 0.2195f, 0.6326f, 0.8255f, 0.9522f, 1.0f };
        const float v = static_cast<float>(b[118] & 0x7F);
        int i = 1;
        while (i < 5 && v > kKnob[i]) ++i;
        p.set(P_AUTOPAN_RATE, kRate[i - 1] + (kRate[i] - kRate[i - 1]) * (v - kKnob[i - 1]) / (kKnob[i] - kKnob[i - 1]));
    }
    p.set(P_AUTOPAN_SYNC, static_cast<float>(mapSync(b[119] & 0x7F, 34)));
    p.set(P_AUTOPAN_DEPTH, u7(b[120]));

    // 125: voice level to output & effects
    {
        const float vol = (0.25f + 0.6f * u7(b[125])) * std::pow(10.0f, distVolDb / 40.0f);   // gain = volume^2
        p.set(P_VOLUME, vol > 1.0f ? 1.0f : vol);
    }
}

// ---- containers ------------------------------------------------------------------------------------------------------
ImportResult VStationImporter::importSysEx(const uint8_t* d, size_t len, TinyVPatch* out, int maxOut, const char* nameHint)
{
    Collector c{ out, maxOut, nameHint, ImportResult{} };
    if (d && out && maxOut > 0) c.scanSysEx(d, len);
    return c.finish(ImportFormat::SysEx);
}

ImportResult VStationImporter::importMidiFile(const uint8_t* d, size_t len, TinyVPatch* out, int maxOut, const char* nameHint)
{
    Collector c{ out, maxOut, nameHint, ImportResult{} };
    if (!d || !out || maxOut <= 0 || len < 14 || std::memcmp(d, "MThd", 4) != 0) return c.finish(ImportFormat::MidiFile);

    uint8_t sx[2048];   // one reassembled SysEx message (V-Station dumps are 270 bytes)
    size_t pos = 8 + be32(d + 4);
    while (pos + 8 <= len) {
        const size_t clen = be32(d + pos + 4);
        const size_t start = pos + 8;
        const size_t end = (start + clen <= len) ? start + clen : len;
        if (std::memcmp(d + pos, "MTrk", 4) == 0) {
            char trackName[kPatchNameLen + 1] = { 0 };
            size_t p = start, sxLen = 0;
            bool pending = false;
            uint8_t running = 0;
            while (p < end) {
                uint32_t delta, n;
                if (!readVarLen(d, end, p, delta) || p >= end) break;
                uint8_t st = d[p];
                if (st == 0xFF) {                       // meta event
                    if (p + 2 > end) break;
                    const uint8_t type = d[p + 1];
                    p += 2;
                    if (!readVarLen(d, end, p, n) || p + n > end) break;
                    if (type == 0x03 && n > 0) {
                        const size_t m = n < kPatchNameLen ? n : kPatchNameLen;
                        std::memcpy(trackName, d + p, m);
                        trackName[m] = 0;
                        if (!printableName(trackName, static_cast<int>(m))) trackName[0] = 0;
                    }
                    p += n;
                    running = 0;
                } else if (st == 0xF0 || st == 0xF7) {  // sysex / continuation or escape
                    ++p;
                    if (!readVarLen(d, end, p, n) || p + n > end) break;
                    if (st == 0xF0) { sx[0] = 0xF0; sxLen = 1; pending = true; }
                    if (pending) {
                        for (uint32_t i = 0; i < n && sxLen < sizeof sx; ++i) sx[sxLen++] = d[p + i];
                        if (sxLen > 1 && sx[sxLen - 1] == 0xF7) {
                            c.addMessage(sx, sxLen, trackName[0] ? trackName : nullptr);
                            pending = false;
                            sxLen = 0;
                        }
                    } else {
                        c.scanSysEx(d + p, n, trackName[0] ? trackName : nullptr);   // escaped raw bytes
                    }
                    p += n;
                    running = 0;
                } else {                                // channel message (running status allowed)
                    if (st & 0x80) { running = st; ++p; }
                    else if (!running) break;
                    const uint8_t hi = running & 0xF0;
                    p += (hi == 0xC0 || hi == 0xD0) ? 1 : 2;
                }
            }
        }
        pos = start + clen;
    }
    return c.finish(ImportFormat::MidiFile);
}

ImportResult VStationImporter::importVstPreset(const uint8_t* d, size_t len, TinyVPatch* out, int maxOut, const char* nameHint)
{
    Collector c{ out, maxOut, nameHint, ImportResult{} };
    const ImportFormat f = detect(d, len);
    if (d && out && maxOut > 0) importVst(c, d, len, 0);
    return c.finish(f == ImportFormat::Fxb ? ImportFormat::Fxb : ImportFormat::Fxp);
}

ImportResult VStationImporter::importAny(const uint8_t* d, size_t len, TinyVPatch* out, int maxOut, const char* nameHint)
{
    switch (detect(d, len)) {
    case ImportFormat::SysEx: return importSysEx(d, len, out, maxOut, nameHint);
    case ImportFormat::MidiFile: return importMidiFile(d, len, out, maxOut, nameHint);
    case ImportFormat::Fxp:
    case ImportFormat::Fxb: return importVstPreset(d, len, out, maxOut, nameHint);
    case ImportFormat::Json: {
        ImportResult r;
        r.format = ImportFormat::Json;
        const int n = parsePatchesJson(reinterpret_cast<const char*>(d), len, out, maxOut);
        r.count = n > 0 ? n : 0;
        std::snprintf(r.message, sizeof r.message, n > 0 ? "JSON: %d patch%s" : "JSON: no TinyV patches found", r.count, r.count == 1 ? "" : "es");
        return r;
    }
    default: {
        ImportResult r;
        std::snprintf(r.message, sizeof r.message, "Unrecognised file (expected .syx, .mid, .fxp, .fxb or .json)");
        return r;
    }
    }
}

} // namespace tinyv
