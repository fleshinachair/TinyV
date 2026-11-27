// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV - preset layer tests: K-Station / V-Station SysEx (270-byte dumps, banks, pair dumps, nibble order, X-Station),
// MIDI-file and FXP/FXB containers, JSON round trips, allocation-free import, and a factory-bank level audit.
#include "TestUtil.h"

#include <cmath>
#include <cstdint>

#include "../dsp/TinyVEngine.h"
#include "../presets/FactoryPresets.h"
#include "../presets/KStationMaps.h"
#include "../presets/PatchJson.h"
#include "../presets/VStationImporter.h"

using namespace tinyv;

namespace {

static uint8_t g_buf[1 << 16];
static TinyVPatch g_patches[64];
static char g_json[1 << 18];

// A program block with recognisable values in every section the importer maps.
void makeBlock(uint8_t b[128], uint8_t seed)
{
    for (int i = 0; i < 128; ++i) b[i] = 64;                  // signed zero / mid everywhere
    b[0] = static_cast<uint8_t>(3 | (2 << 3) | (1 << 5));     // unison 4 voices, poly, 24 dB
    b[1] = 90;                                                // unison detune
    b[3] = 0;                                                 // no portamento
    b[5] = static_cast<uint8_t>(2 | (3 << 2) | (1 << 4) | (1 << 6));   // osc1 saw, osc2 square, osc3 tri, linear glide
    b[6] = static_cast<uint8_t>(1 | (2 << 2) | (0 << 4) | (1 << 6));   // octaves 0, +1, -1, sync on
    b[7] = 64 + 7;                                            // osc1 +7 st
    b[8] = 64 - 12;                                           // osc1 -12 ct
    b[16] = 64 + 25;                                          // osc2 +25 ct
    b[20] = 64 + 32;                                          // osc2 PW position
    b[37] = 127; b[38] = 64; b[39] = 0; b[40] = 10; b[41] = 30;      // mixer
    b[43] = 20; b[44] = 100; b[46] = static_cast<uint8_t>(seed);     // drive, resonance, cutoff
    b[47] = 127;                                              // key tracking
    b[52] = 64 + 32;                                          // filter env depth +32 (measured map)
    b[62] = 0; b[63] = 70; b[64] = 127; b[65] = 50;           // amp ADSR
    b[78] = static_cast<uint8_t>((3 << 2) | (2 << 4));        // LFO1 S/H, LFO2 square
    b[79] = static_cast<uint8_t>(1 << 1);                     // LFO1 keysync
    b[80] = 1;                                                // amp env multi, mod env single
    b[87] = 4;                                                // arp pattern "order" -> Played
    b[88] = static_cast<uint8_t>(2 | (1 << 2));               // 3 octaves, arp on
    b[100] = 127; b[103] = 0; b[104] = 64; b[105] = 100;      // delay (105: stereo width)
    b[107] = 0; b[110] = 80; b[121] = 1 << 3;                 // chorus send with phaser bit
    b[117] = 64 - 32;                                         // pan left 0.5
}

void checkKnobMaps()
{
    const float* maps[] = { kKsCutoff24, kKsCutoff12, kKsResonance, kKsDrive, kKsAttack, kKsDecay, kKsRelease, kKsUniDetune,
                            kKsLfoRate, kKsLfoDelay, kKsGlide };
    for (const float* m : maps)
        for (int v = 0; v < 128; ++v) {
            CHECK(m[v] >= 0.0f && m[v] <= 1.0f);
            if (v > 0) CHECK(m[v] >= m[v - 1]);
        }
    CHECK(kKsDrive[0] == 0.0f && kKsUniDetune[0] == 0.0f && kKsCutoff24[127] == 1.0f && kKsCutoff12[127] == 1.0f);
    // signed depth maps: odd-symmetric around knob 64, monotone, -1..1
    const float* signedMaps[] = { kKsDepthPitch, kKsDepthFilter };
    for (const float* m : signedMaps) {
        CHECK(m[64] == 0.0f && m[127] == 1.0f && m[0] == -1.0f);
        for (int v = 1; v < 128; ++v) CHECK(m[v] >= m[v - 1]);
        for (int d = 1; d < 64; ++d) CHECK(std::fabs(m[64 + d] + m[64 - d]) < 1e-4f);
    }
}

void checkMapped(const TinyVPatch& p, uint8_t seed)
{
    CHECK(p.get(P_UNISON) == 4.0f);
    CHECK(p.get(P_VOICE_MODE) == VM_POLY);
    CHECK(p.get(P_FILTER_SLOPE) == 1.0f);
    CHECK(std::fabs(p.get(P_UNI_DETUNE) - kKsUniDetune[90]) < 1e-4f);
    CHECK(p.get(P_OSC1_WAVE) == OW_SAW && p.get(P_OSC2_WAVE) == OW_PULSE && p.get(P_OSC3_WAVE) == OW_TRI);
    CHECK(p.get(P_GLIDE_MODE) == 1.0f);
    CHECK(p.get(P_OSC1_OCT) == 0.0f && p.get(P_OSC2_OCT) == 1.0f && p.get(P_OSC3_OCT) == -1.0f);
    CHECK(p.get(P_SYNC) == 1.0f);
    CHECK(p.get(P_OSC1_SEMI) == 7.0f);
    CHECK(p.get(P_OSC1_CENTS) == -12.0f);
    CHECK(p.get(P_OSC2_CENTS) == 25.0f);
    CHECK(std::fabs(p.get(P_OSC2_PW) - 96.0f / 128.0f) < 1e-4f);      // duty = knob / 128
    CHECK(p.get(P_OSC1_LEVEL) == 1.0f && p.get(P_OSC3_LEVEL) == 0.0f);
    CHECK(std::fabs(p.get(P_RESONANCE) - kKsResonance[100]) < 1e-4f);
    CHECKF(std::fabs(p.get(P_CUTOFF) - kKsCutoff24[seed]) < 1e-4f, "cutoff %f", (double)p.get(P_CUTOFF));
    CHECK(std::fabs(p.get(P_FILTER_ENV) - kKsDepthFilter[96]) < 1e-4f);
    CHECK(p.get(P_FILTER_VEL) == 0.0f);
    CHECK(p.get(P_ENV1_SUSTAIN) == 1.0f);
    CHECK(p.get(P_ENV1_ATTACK) == kKsAttack[0] && p.get(P_ENV1_DECAY) == kKsDecay[70] && p.get(P_ENV1_RELEASE) == kKsRelease[50]);
    CHECK(p.get(P_LFO1_WAVE) == LW_SH && p.get(P_LFO2_WAVE) == LW_SQUARE);
    CHECK(p.get(P_LFO1_KEYSYNC) == 1.0f && p.get(P_LFO2_KEYSYNC) == 0.0f);
    CHECK(p.get(P_ENV1_TRIGGER) == 1.0f && p.get(P_ENV2_TRIGGER) == 0.0f);
    CHECK(p.get(P_ARP_MODE) == AM_PLAYED && p.get(P_ARP_OCTAVES) == 3.0f && p.get(P_ARP_ON) == 1.0f);
    CHECK(p.get(P_DELAY_PINGPONG) == 0.0f && std::fabs(p.get(P_DELAY_WIDTH) - 100.0f / 127.0f) < 1e-4f && p.get(P_DELAY_SYNC) == 0.0f);
    CHECK(p.get(P_MOD_MODE) == MM_PHASER);
    CHECK(std::fabs(p.get(P_PAN) + 0.5f) < 1e-4f);
}

size_t putVarLen(uint8_t* o, uint32_t v)
{
    uint8_t tmp[4];
    int n = 0;
    do { tmp[n++] = static_cast<uint8_t>(v & 0x7F); v >>= 7; } while (v && n < 4);
    size_t w = 0;
    while (n > 0) { --n; o[w++] = static_cast<uint8_t>(tmp[n] | (n ? 0x80 : 0)); }
    return w;
}

void put32(uint8_t* o, uint32_t v) { o[0] = (uint8_t)(v >> 24); o[1] = (uint8_t)(v >> 16); o[2] = (uint8_t)(v >> 8); o[3] = (uint8_t)v; }

// Arpeggiator and tempo-sync bytes against the K-Station's tables.
void checkSyncAndArpBytes()
{
    uint8_t block[128];
    uint8_t msg[600];
    auto load = [&]() {
        const int n = VStationImporter::encodeProgramDump(block, 0, 0, msg, sizeof msg);
        CHECK(VStationImporter::importAny(msg, static_cast<size_t>(n), g_patches, 64, "Sync").count == 1);
        return g_patches[0];
    };
    makeBlock(block, 77);
    // arp: byte 85 is 0..15 (1/32T .. 1 bar); "1 bar triplet" (13) has no TinyV division and takes the nearest
    const int arpExpect[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 13, 14 };
    for (int v = 0; v < 16; ++v) {
        block[85] = static_cast<uint8_t>(v);
        CHECKF(load().get(P_ARP_RATE) == static_cast<float>(arpExpect[v]), "arp sync %d", v);
    }
    // LFO / delay / pan: 0 = off, then the same table from 1/32T
    const struct { int byte, expect; } lfo[] = { { 0, 0 }, { 1, 1 }, { 4, 4 }, { 10, 10 }, { 16, 15 }, { 20, 16 },
                                                  { 23, 17 }, { 34, 17 } };
    for (const auto& c : lfo) {
        block[73] = block[103] = block[119] = static_cast<uint8_t>(c.byte);
        const TinyVPatch p = load();
        CHECKF(p.get(P_LFO1_SYNC) == static_cast<float>(c.expect), "lfo sync %d -> %f", c.byte, (double)p.get(P_LFO1_SYNC));
        CHECK(p.get(P_AUTOPAN_SYNC) == static_cast<float>(c.expect));
        if (c.byte <= 19) CHECK(p.get(P_DELAY_SYNC) == static_cast<float>(c.expect));
    }
    block[86] = 64;
    CHECK(std::fabs(load().get(P_ARP_GATE) - 0.658f) < 1e-3f);
    block[86] = 100;
    CHECK(load().get(P_ARP_GATE) == 1.0f);
    block[87] = 3;
    CHECK(load().get(P_ARP_MODE) == AM_UPDOWN2);
}

void testSysEx()
{
    std::printf("== SysEx (K-Station / V-Station)\n");
    uint8_t block[128], back[2][128];
    char names[2][kPatchNameLen + 1];
    checkSyncAndArpBytes();
    makeBlock(block, 77);

    // Single 270-byte program dump, high nibble first
    uint8_t msg[600];
    const int n = VStationImporter::encodeProgramDump(block, 2, 37, msg, sizeof msg);
    CHECKF(n == 270, "program dump is %d bytes", n);
    CHECK(msg[0] == 0xF0 && msg[5] == 0x41 && msg[n - 1] == 0xF7);
    int bank = -1, prog = -1, type = -1;
    CHECK(VStationImporter::decodeSysExMessage(msg, (size_t)n, back, names, &bank, &prog, &type) == 1);
    CHECK(std::memcmp(block, back[0], 128) == 0);
    CHECK(bank == 2 && prog == 37 && type == 1);
    ImportResult r = VStationImporter::importAny(msg, (size_t)n, g_patches, 64, "Lead");
    CHECK(r.format == ImportFormat::SysEx && r.count == 1);
    checkMapped(g_patches[0], 77);
    CHECKF(std::strcmp(g_patches[0].name, "Lead 2-37") == 0, "name '%s'", g_patches[0].name);

    // Same dump with the nibbles swapped (low nibble first) must decode identically
    uint8_t swapped[270];
    std::memcpy(swapped, msg, 270);
    for (int i = 0; i < 128; ++i) { swapped[13 + 2 * i] = msg[13 + 2 * i + 1]; swapped[13 + 2 * i + 1] = msg[13 + 2 * i]; }
    CHECK(VStationImporter::decodeSysExMessage(swapped, 270, back, names) == 1);
    CHECK(std::memcmp(block, back[0], 128) == 0);

    // X-Station device byte is accepted, other Novation devices are not
    msg[5] = 0x42;
    CHECK(VStationImporter::decodeSysExMessage(msg, (size_t)n, back, names) == 1);
    msg[5] = 0x33;
    CHECK(VStationImporter::decodeSysExMessage(msg, (size_t)n, back, names) == 0);
    msg[5] = 0x41;

    // Raw (un-nibbled) 128-byte data block, current-sound message type
    uint8_t raw[13 + 128 + 1] = { 0xF0, 0x00, 0x20, 0x29, 0x01, 0x41, 0x7F, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00 };
    std::memcpy(raw + 13, block, 128);
    raw[sizeof raw - 1] = 0xF7;
    r = VStationImporter::importSysEx(raw, sizeof raw, g_patches, 64, "Current");
    CHECK(r.count == 1);
    checkMapped(g_patches[0], 77);
    CHECKF(std::strcmp(g_patches[0].name, "Current") == 0, "single current-sound named after the file: '%s'", g_patches[0].name);

    // Program pair dump: two programs in one message
    uint8_t pair[13 + 512 + 1];
    uint8_t blockB[128];
    makeBlock(blockB, 33);
    std::memcpy(pair, msg, 13);
    pair[7] = 0x02; pair[12] = 10;
    for (int i = 0; i < 128; ++i) {
        pair[13 + 2 * i] = (uint8_t)(block[i] >> 4); pair[13 + 2 * i + 1] = (uint8_t)(block[i] & 15);
        pair[13 + 256 + 2 * i] = (uint8_t)(blockB[i] >> 4); pair[13 + 256 + 2 * i + 1] = (uint8_t)(blockB[i] & 15);
    }
    pair[sizeof pair - 1] = 0xF7;
    r = VStationImporter::importSysEx(pair, sizeof pair, g_patches, 64, "Pair");
    CHECK(r.count == 2);
    checkMapped(g_patches[0], 77);
    checkMapped(g_patches[1], 33);
    CHECKF(std::strcmp(g_patches[1].name, "Pair 2-11") == 0, "pair name '%s'", g_patches[1].name);

    // Multi-patch bank file: 5 dumps back to back, plus junk and a truncated message between them
    size_t len = 0;
    for (int k = 0; k < 5; ++k) {
        makeBlock(block, (uint8_t)(20 + k));
        len += (size_t)VStationImporter::encodeProgramDump(block, 1, (uint8_t)k, g_buf + len, (int)(sizeof g_buf - len));
        if (k == 2) { const uint8_t junk[] = { 0x00, 0xF0, 0x00, 0x20, 0x29, 0x01, 0x41, 0x7F, 0x01, 0xF7, 0x55 }; std::memcpy(g_buf + len, junk, sizeof junk); len += sizeof junk; }
    }
    r = VStationImporter::importAny(g_buf, len, g_patches, 64, "My Bank");
    CHECKF(r.count == 5, "bank import count %d", r.count);
    CHECK(r.skipped == 1);
    for (int k = 0; k < 5 && k < r.count; ++k) CHECK(std::fabs(g_patches[k].get(P_CUTOFF) - kKsCutoff24[20 + k]) < 1e-4f);
    CHECKF(std::strcmp(g_patches[4].name, "My Bank 1-04") == 0, "bank name '%s'", g_patches[4].name);

    // maxOut limit
    r = VStationImporter::importAny(g_buf, len, g_patches, 3, "Cap");
    CHECK(r.count == 3 && r.truncated);

    // A 16-character name appended after the program data (nibble pairs) is preserved
    uint8_t named[270 + 32];
    makeBlock(block, 99);
    VStationImporter::encodeProgramDump(block, 1, 5, named, sizeof named);
    const char* nm = "Hyperspace Lead!";
    for (int i = 0; i < 16; ++i) { named[269 + 2 * i] = (uint8_t)(nm[i] >> 4); named[269 + 2 * i + 1] = (uint8_t)(nm[i] & 15); }
    named[sizeof named - 1] = 0xF7;
    r = VStationImporter::importSysEx(named, sizeof named, g_patches, 64, "X");
    CHECK(r.count == 1);
    CHECKF(std::strcmp(g_patches[0].name, "Hyperspace Lead!") == 0, "appended name '%s'", g_patches[0].name);
}

void testMidiFile()
{
    std::printf("== MIDI file with embedded SysEx\n");
    uint8_t block[128], dump[270];
    size_t w = 0;
    std::memcpy(g_buf, "MThd", 4); put32(g_buf + 4, 6);
    g_buf[8] = 0; g_buf[9] = 0; g_buf[10] = 0; g_buf[11] = 1; g_buf[12] = 0; g_buf[13] = 96;
    w = 14;
    std::memcpy(g_buf + w, "MTrk", 4);
    const size_t lenPos = w + 4;
    w += 8;
    const size_t trackStart = w;
    // track name
    g_buf[w++] = 0; g_buf[w++] = 0xFF; g_buf[w++] = 0x03; g_buf[w++] = 8; std::memcpy(g_buf + w, "MidiBank", 8); w += 8;
    // a note with running status
    g_buf[w++] = 0; g_buf[w++] = 0x90; g_buf[w++] = 60; g_buf[w++] = 100;
    g_buf[w++] = 10; g_buf[w++] = 60; g_buf[w++] = 0;
    for (int k = 0; k < 2; ++k) {
        makeBlock(block, (uint8_t)(50 + k));
        VStationImporter::encodeProgramDump(block, 3, (uint8_t)(k + 1), dump, sizeof dump);
        g_buf[w++] = 0;
        if (k == 0) {          // complete F0 event
            g_buf[w++] = 0xF0;
            w += putVarLen(g_buf + w, 269);
            std::memcpy(g_buf + w, dump + 1, 269); w += 269;
        } else {               // split into F0 + F7 continuation packets
            g_buf[w++] = 0xF0; w += putVarLen(g_buf + w, 100); std::memcpy(g_buf + w, dump + 1, 100); w += 100;
            g_buf[w++] = 5; g_buf[w++] = 0xF7; w += putVarLen(g_buf + w, 169); std::memcpy(g_buf + w, dump + 101, 169); w += 169;
        }
    }
    g_buf[w++] = 0; g_buf[w++] = 0xFF; g_buf[w++] = 0x2F; g_buf[w++] = 0;
    put32(g_buf + lenPos, (uint32_t)(w - trackStart));

    CHECK(VStationImporter::detect(g_buf, w) == ImportFormat::MidiFile);
    const ImportResult r = VStationImporter::importAny(g_buf, w, g_patches, 64, "song");
    CHECKF(r.count == 2, "midi count %d", r.count);
    if (r.count == 2) {
        CHECK(std::fabs(g_patches[0].get(P_CUTOFF) - kKsCutoff24[50]) < 1e-4f);
        CHECK(std::fabs(g_patches[1].get(P_CUTOFF) - kKsCutoff24[51]) < 1e-4f);
        CHECKF(std::strcmp(g_patches[1].name, "song 3-02") == 0, "midi name '%s'", g_patches[1].name);
    }
}

size_t writeFxpHeader(uint8_t* o, const char* magic, uint32_t numParams, const char* name)
{
    std::memcpy(o, "CcnK", 4);
    std::memcpy(o + 8, magic, 4);
    put32(o + 12, 1);
    std::memcpy(o + 16, "NvVS", 4);
    put32(o + 20, 1);
    put32(o + 24, numParams);
    std::memset(o + 28, 0, 28);
    if (name) std::memcpy(o + 28, name, std::strlen(name));
    return 56;
}

void testFxp()
{
    std::printf("== FXP / FXB\n");
    uint8_t block[128], dump[270];
    makeBlock(block, 61);
    VStationImporter::encodeProgramDump(block, 1, 0, dump, sizeof dump);

    // FPCh with a SysEx dump inside the chunk; program name from the FXP header
    size_t w = writeFxpHeader(g_buf, "FPCh", 0, "Chunky Lead");
    put32(g_buf + w, 270 + 8); w += 4;
    std::memcpy(g_buf + w, "HDR4", 4); w += 4;           // some leading bytes before the SysEx
    std::memcpy(g_buf + w, dump, 270); w += 270;
    std::memset(g_buf + w, 0, 4); w += 4;
    put32(g_buf + 4, (uint32_t)(w - 8));
    CHECK(VStationImporter::detect(g_buf, w) == ImportFormat::Fxp);
    ImportResult r = VStationImporter::importAny(g_buf, w, g_patches, 64, "file");
    CHECK(r.count == 1 && !r.heuristic);
    if (r.count) { checkMapped(g_patches[0], 61); CHECKF(std::strcmp(g_patches[0].name, "Chunky Lead") == 0, "fxp name '%s'", g_patches[0].name); }

    // FxCk parameter program (heuristic mapping: first 128 params as the program block)
    w = writeFxpHeader(g_buf, "FxCk", 128, "Params");
    for (int i = 0; i < 128; ++i) {
        const float f = block[i] / 127.0f;
        uint32_t u;
        std::memcpy(&u, &f, 4);
        put32(g_buf + w, u); w += 4;
    }
    r = VStationImporter::importAny(g_buf, w, g_patches, 64, "file");
    CHECK(r.count == 1 && r.heuristic);
    if (r.count) checkMapped(g_patches[0], 61);

    // FBCh bank chunk with 3 dumps
    w = writeFxpHeader(g_buf, "FBCh", 3, nullptr);
    std::memset(g_buf + 28, 0, 128);
    w = 156;
    put32(g_buf + w, 3 * 270); w += 4;
    for (int k = 0; k < 3; ++k) {
        makeBlock(block, (uint8_t)(10 + k));
        VStationImporter::encodeProgramDump(block, 1, (uint8_t)k, g_buf + w, 270); w += 270;
    }
    CHECK(VStationImporter::detect(g_buf, w) == ImportFormat::Fxb);
    r = VStationImporter::importAny(g_buf, w, g_patches, 64, "bank");
    CHECKF(r.count == 3 && r.format == ImportFormat::Fxb, "fxb count %d", r.count);

    // FxBk bank of two FPCh programs
    w = writeFxpHeader(g_buf, "FxBk", 2, nullptr);
    std::memset(g_buf + 28, 0, 128);
    w = 156;
    for (int k = 0; k < 2; ++k) {
        const size_t start = w;
        char nm[16];
        std::snprintf(nm, sizeof nm, "Prog %d", k + 1);
        w += writeFxpHeader(g_buf + w, "FPCh", 0, nm);
        put32(g_buf + w, 270); w += 4;
        makeBlock(block, (uint8_t)(40 + k));
        VStationImporter::encodeProgramDump(block, 1, (uint8_t)k, g_buf + w, 270); w += 270;
        put32(g_buf + start + 4, (uint32_t)(w - start - 8));
    }
    r = VStationImporter::importAny(g_buf, w, g_patches, 64, "bank");
    CHECKF(r.count == 2, "fxbk count %d", r.count);
    if (r.count == 2) CHECKF(std::strcmp(g_patches[1].name, "Prog 2") == 0, "fxbk name '%s'", g_patches[1].name);

    // Garbage is rejected cleanly
    const uint8_t junk[] = "CcnK\0\0\0\0ZZZZ";
    r = VStationImporter::importAny(junk, sizeof junk, g_patches, 64, "junk");
    CHECK(r.count == 0);
}

void testJson()
{
    std::printf("== JSON round trip\n");
    for (int i = 0; i < kFactoryPresetCount; ++i) {
        TinyVPatch a, b;
        CHECK(buildFactoryPreset(i, a));
        const int n = writePatchJson(a, g_json, sizeof g_json);
        CHECK(n > 0);
        CHECK(parsePatchesJson(g_json, (size_t)n, &b, 1) == 1);
        CHECKF(std::strcmp(a.name, b.name) == 0, "name %s vs %s", a.name, b.name);
        for (int k = 0; k < P_COUNT; ++k) {
            if (kParams[k].flags & PF_NOT_IN_PATCH) continue;
            CHECKF(std::fabs(a.values[k] - b.values[k]) <= 1e-4f * (1.0f + std::fabs(a.values[k])), "%s %s: %f vs %f",
                   a.name, kParams[k].key, (double)a.values[k], (double)b.values[k]);
        }
    }
    // Whole bank
    TinyVPatch bank[kFactoryPresetCount];
    for (int i = 0; i < kFactoryPresetCount; ++i) buildFactoryPreset(i, bank[i]);
    const int n = writeBankJson(bank, kFactoryPresetCount, "Factory", g_json, sizeof g_json);
    CHECK(n > 0);
    char bname[40];
    CHECK(parsePatchesJson(g_json, (size_t)n, g_patches, 64, bname) == kFactoryPresetCount);
    CHECK(std::strcmp(bname, "Factory") == 0);
    CHECK(std::strcmp(g_patches[31].name, factoryPresetName(31)) == 0);
    CHECK(VStationImporter::detect(reinterpret_cast<const uint8_t*>(g_json), (size_t)n) == ImportFormat::Json);
    std::printf("   factory bank JSON: %d bytes\n", n);

    // Lenient input: enum names, flat keys, unknown keys, booleans
    const char* t = "{ \"name\": \"Hand Made\", \"osc1_wave\": \"Pulse\", \"params\": { \"filter_type\": \"HP\", \"sync\": true, "
                    "\"cutoff\": 0.25, \"bogus\": [1, {\"x\": null}] }, \"extra\": 5 }";
    TinyVPatch h;
    CHECK(parsePatchesJson(t, std::strlen(t), &h, 1) == 1);
    CHECK(h.get(P_OSC1_WAVE) == OW_PULSE && h.get(P_FILTER_TYPE) == FT_HP && h.get(P_SYNC) == 1.0f);
    CHECK(std::fabs(h.get(P_CUTOFF) - 0.25f) < 1e-6f && std::strcmp(h.name, "Hand Made") == 0);
    CHECK(h.get(P_RESONANCE) == kParams[P_RESONANCE].def);
    // Malformed
    const char* bad = "{ \"name\": \"x\", \"params\": { \"cutoff\": }";
    CHECK(parsePatchesJson(bad, std::strlen(bad), &h, 1) == -1);
    // Small buffer reports overflow instead of truncating silently
    char tiny[64];
    CHECK(writePatchJson(bank[0], tiny, sizeof tiny) == -1);
}

void testNoAlloc()
{
    std::printf("== allocation-free import\n");
    uint8_t block[128];
    size_t len = 0;
    for (int k = 0; k < 20; ++k) {
        makeBlock(block, (uint8_t)k);
        len += (size_t)VStationImporter::encodeProgramDump(block, 1, (uint8_t)k, g_buf + len, (int)(sizeof g_buf - len));
    }
    TinyVPatch one;
    buildFactoryPreset(3, one);
    long allocs;
    {
        AllocWindow win;
        VStationImporter::importAny(g_buf, len, g_patches, 64, "alloc");
        const int n = writePatchJson(one, g_json, sizeof g_json);
        parsePatchesJson(g_json, (size_t)n, g_patches, 64);
        allocs = win.count();
    }
    CHECKF(allocs == 0, "%ld allocations during import/JSON", allocs);
}

void testFactoryAudit()
{
    std::printf("== factory bank audit (chord level, ceiling, denormals)\n");
    static TinyVEngine e(44100.0f);
    static float L[128], R[128];
    double levels[kFactoryPresetCount];
    for (int i = 0; i < kFactoryPresetCount; ++i) {
        TinyVPatch p;
        buildFactoryPreset(i, p);
        e.reset();
        e.setParameterValue(P_TEMPO, 120.0f);
        e.loadPatch(p);
        const bool mono = p.get(P_VOICE_MODE) != VM_POLY;
        const int chord[3] = { 48, 55, 60 };
        const int notes = mono ? 1 : 3;
        for (int k = 0; k < notes; ++k) e.noteOn(chord[k] + (p.get(P_OSC1_OCT) < 0 ? 12 : 0), 0.8f);
        // Loudness = the loudest 100 ms window while the chord is held (3 s) and released: fair to plucks and pads alike.
        double win = 0.0, best = 0.0;
        int winBlocks = 0;
        float peak = 0.0f;
        bool finite = true;
        for (int b = 0; b < 1380; ++b) {
            if (b == 1035) for (int k = 0; k < notes; ++k) e.noteOff(chord[k] + (p.get(P_OSC1_OCT) < 0 ? 12 : 0));
            e.processBlock(L, R, 128);
            for (int s = 0; s < 128; ++s) {
                finite = finite && std::isfinite(L[s]) && std::isfinite(R[s]);
                peak = std::fmax(peak, std::fmax(std::fabs(L[s]), std::fabs(R[s])));
                win += 0.5 * (L[s] * L[s] + R[s] * R[s]);
            }
            if (++winBlocks == 34) {   // 34 x 128 frames = 99 ms
                best = std::fmax(best, win / (34.0 * 128.0));
                win = 0.0;
                winBlocks = 0;
            }
        }
        const double sum = best;
        const long cnt = 1;
        levels[i] = 10.0 * std::log10(sum / (double)cnt + 1e-20);
        std::printf("   %2d %-16s %-9s loudest 100 ms %6.1f dB  peak %.3f\n", i + 1, p.name, factoryPresetCategory(i), levels[i], (double)peak);
        CHECKF(finite, "%s produced NaN/Inf", p.name);
        CHECKF(peak < 0.99f, "%s peaks at %.3f (limiter engaged hard)", p.name, (double)peak);
        CHECKF(e.debugCountDenormals() == 0, "%s left denormals", p.name);
    }
    double sorted[kFactoryPresetCount];
    std::memcpy(sorted, levels, sizeof sorted);
    for (int i = 1; i < kFactoryPresetCount; ++i)
        for (int j = i; j > 0 && sorted[j - 1] > sorted[j]; --j) { const double t = sorted[j]; sorted[j] = sorted[j - 1]; sorted[j - 1] = t; }
    const double median = 0.5 * (sorted[15] + sorted[16]);
    std::printf("   median %.1f dB\n", median);
    for (int i = 0; i < kFactoryPresetCount; ++i)
        CHECKF(std::fabs(levels[i] - median) <= 6.0, "%s is %.1f dB from the bank median", factoryPresetName(i), levels[i] - median);
}

} // namespace

int main()
{
    std::printf("TinyV preset tests\n");
    checkKnobMaps();
    testSysEx();
    testMidiFile();
    testFxp();
    testJson();
    testNoAlloc();
    testFactoryAudit();
    return testSummary("test_presets");
}
