// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV - importer for Novation K-Station / V-Station sound data.
//
// Containers:
//   * SysEx (.syx): single program dumps and multi-patch bank files. Message layout per the K-Station manual
//     ("MIDI System Exclusive Message Formats", appendix A-6 .. A-10):
//         F0 00 20 29 01 41 <sysex ch> <msg type> <control> <ver> <ver inc> <bank> <program> <data...> F7
//     msg type 00 = current sound, 01 = program dump, 02 = program pair dump (two programs). The program block is 128
//     parameter bytes; on the wire each byte is sent as two 4-bit nibbles, so a single dump is 13 + 256 + 1 = 270 bytes.
//     Device byte 0x42 (X-Station) is accepted leniently; its extra parameters are ignored.
//   * Standard MIDI files (.mid) with the dumps embedded as SysEx events (the V-Station's own export format).
//   * VST2 .fxp / .fxb ("CcnK"): opaque chunks are scanned for embedded Novation SysEx; parameter-style programs and raw
//     128-byte chunks are mapped heuristically (the V-Station chunk format is not publicly documented) and flagged.
//   * TinyV JSON patches / banks (see PatchJson.h).
//
// The K-Station program block has no name field: patches are named from the source (file name, bank/program number,
// MIDI track name, FXP program name), or from a 16-character name appended after the program data when one is present.
//
// Allocation-free and bounded (scratch buffers live on the stack, < 4 KB), so it can run on the Move's audio callback.
#pragma once

#include <cstddef>
#include <cstdint>

#include "../dsp/TinyVPatch.h"

namespace tinyv {

enum class ImportFormat : uint8_t { Unknown, SysEx, MidiFile, Fxp, Fxb, Json };

struct ImportResult {
    int count = 0;              // patches written
    int skipped = 0;            // messages / programs that were recognised as data but could not be used
    ImportFormat format = ImportFormat::Unknown;
    bool heuristic = false;     // some patches came from an undocumented layout (FXP params / raw chunks)
    bool truncated = false;     // more patches than maxOut
    char message[96] = { 0 };   // short human-readable summary
};

class VStationImporter {
public:
    static constexpr int kBlockSize = 128;

    static ImportFormat detect(const uint8_t* data, size_t len);
    static const char* formatName(ImportFormat f);

    // Parses any supported container. `nameHint` (e.g. the file name without extension) names unnamed patches.
    static ImportResult importAny(const uint8_t* data, size_t len, TinyVPatch* out, int maxOut, const char* nameHint);

    static ImportResult importSysEx(const uint8_t* data, size_t len, TinyVPatch* out, int maxOut, const char* nameHint);
    static ImportResult importMidiFile(const uint8_t* data, size_t len, TinyVPatch* out, int maxOut, const char* nameHint);
    static ImportResult importVstPreset(const uint8_t* data, size_t len, TinyVPatch* out, int maxOut, const char* nameHint);

    // Maps one 128-byte K-Station program block onto a TinyV patch (name left as given).
    static void decodeProgramBlock(const uint8_t block[kBlockSize], TinyVPatch& out);

    // Builds a 270-byte program dump (nibble-encoded, high nibble first) from a block. Used by tests and for export.
    static int encodeProgramDump(const uint8_t block[kBlockSize], uint8_t bank, uint8_t program, uint8_t* out, int cap);

    // Decodes the program block(s) of one complete SysEx message (F0 .. F7). Returns 0, 1 or 2 blocks; `names` receives
    // an appended patch name per block when the message carries one (empty string otherwise).
    static int decodeSysExMessage(const uint8_t* msg, size_t len, uint8_t blocks[2][kBlockSize], char names[2][kPatchNameLen + 1],
                                  int* bankOut = nullptr, int* programOut = nullptr, int* typeOut = nullptr);
};

} // namespace tinyv
