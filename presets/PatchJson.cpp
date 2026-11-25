// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV - patch / bank JSON. Recursive-descent parser over the caller's text; no allocation, bounded nesting.
#include "PatchJson.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace tinyv {

namespace {

// ---- writer ----------------------------------------------------------------------------------------------------------
struct Writer {
    char* buf;
    int cap, len = 0;
    bool bad = false;

    Writer(char* b, int c) : buf(b), cap(c) { if (cap > 0) buf[0] = 0; else bad = true; }

    void put(const char* fmt, ...)
    {
        if (bad) return;
        va_list ap;
        va_start(ap, fmt);
        const int n = std::vsnprintf(buf + len, static_cast<size_t>(cap - len), fmt, ap);
        va_end(ap);
        if (n < 0 || n >= cap - len) { bad = true; return; }
        len += n;
    }

    void str(const char* s)   // JSON string, printable ASCII only
    {
        put("\"");
        for (; s && *s && !bad; ++s) {
            const unsigned char c = static_cast<unsigned char>(*s);
            if (c == '"' || c == '\\') put("\\%c", c);
            else if (c >= 32 && c < 127) put("%c", c);
            else put("?");
        }
        put("\"");
    }

    int finish() const { return bad ? -1 : len; }
};

void writePatch(Writer& w, const TinyVPatch& p)
{
    w.put("{\"format\":\"tinyv-patch\",\"version\":1,\"name\":");
    w.str(p.name);
    w.put(",\"params\":{");
    bool first = true;
    for (int i = 0; i < P_COUNT; ++i) {
        if (kParams[i].flags & PF_NOT_IN_PATCH) continue;
        const float v = clampPlain(i, p.values[i]);
        w.put("%s\"%s\":", first ? "" : ",", kParams[i].key);
        if (paramIsStepped(i)) w.put("%d", static_cast<int>(v));
        else w.put("%.5g", static_cast<double>(v));
        first = false;
    }
    w.put("}}");
}

// ---- parser ----------------------------------------------------------------------------------------------------------
struct Parser {
    const char* p;
    const char* end;
    int depth = 0;
    bool error = false;

    void ws() { while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) ++p; }
    bool peek(char c) { ws(); return p < end && *p == c; }
    bool eat(char c) { if (peek(c)) { ++p; return true; } return false; }
    bool fail() { error = true; return false; }

    // Decodes a string into out (truncated to cap-1, non-ASCII replaced by '?').
    bool string(char* out, int cap)
    {
        if (!eat('"')) return fail();
        int n = 0;
        while (p < end && *p != '"') {
            char c = *p++;
            if (c == '\\') {
                if (p >= end) return fail();
                const char e = *p++;
                switch (e) {
                case 'n': case 't': case 'r': case 'b': case 'f': c = ' '; break;
                case 'u':
                    if (end - p < 4) return fail();
                    p += 4;
                    c = '?';
                    break;
                default: c = e; break;   // \" \\ \/
                }
            } else if (static_cast<unsigned char>(c) >= 128) {
                c = '?';
            }
            if (out && n < cap - 1) out[n++] = c;
        }
        if (p >= end) return fail();
        ++p;   // closing quote
        if (out && cap > 0) out[n] = 0;
        return true;
    }

    bool number(double& v)
    {
        ws();
        char tmp[48];
        int n = 0;
        while (p < end && n < 47 && (std::strchr("+-0123456789.eE", *p) != nullptr)) tmp[n++] = *p++;
        if (n == 0) return fail();
        tmp[n] = 0;
        char* stop = nullptr;
        v = std::strtod(tmp, &stop);
        return stop != tmp ? true : fail();
    }

    bool literal(const char* word)
    {
        ws();
        const size_t n = std::strlen(word);
        if (static_cast<size_t>(end - p) < n || std::memcmp(p, word, n) != 0) return fail();
        p += n;
        return true;
    }

    bool skipValue()
    {
        ws();
        if (p >= end) return fail();
        if (++depth > 32) return fail();
        bool ok = true;
        if (*p == '{') {
            ++p;
            if (!eat('}')) {
                do { ok = string(nullptr, 0) && eat(':') && skipValue(); } while (ok && eat(','));
                ok = ok && eat('}');
            }
        } else if (*p == '[') {
            ++p;
            if (!eat(']')) {
                do { ok = skipValue(); } while (ok && eat(','));
                ok = ok && eat(']');
            }
        } else if (*p == '"') {
            ok = string(nullptr, 0);
        } else if (*p == 't') {
            ok = literal("true");
        } else if (*p == 'f') {
            ok = literal("false");
        } else if (*p == 'n') {
            ok = literal("null");
        } else {
            double d;
            ok = number(d);
        }
        --depth;
        return ok ? true : fail();
    }

    // A parameter value: number, true/false, or an enum option name.
    bool paramValue(int id, float& out)
    {
        ws();
        if (p >= end) return fail();
        if (*p == '"') {
            char s[40];
            if (!string(s, sizeof s)) return false;
            const int n = enumOptionCount(id);
            for (int i = 0; i < n; ++i) {
                char o[40];
                if (enumOptionName(id, i, o, sizeof o) > 0 && std::strcmp(o, s) == 0) { out = kParams[id].min + static_cast<float>(i); return true; }
            }
            out = static_cast<float>(std::strtod(s, nullptr));
            return true;
        }
        if (*p == 't') { if (!literal("true")) return false; out = 1.0f; return true; }
        if (*p == 'f') { if (!literal("false")) return false; out = 0.0f; return true; }
        double d;
        if (!number(d)) return false;
        out = static_cast<float>(d);
        return true;
    }

    bool params(TinyVPatch& patch, bool& any)
    {
        if (!eat('{')) return fail();
        if (eat('}')) return true;
        do {
            char key[48];
            if (!string(key, sizeof key) || !eat(':')) return fail();
            const int id = findParam(key);
            if (id >= 0 && !(kParams[id].flags & PF_NOT_IN_PATCH)) {
                float v;
                if (!paramValue(id, v)) return false;
                patch.set(id, v);
                any = true;
            } else if (!skipValue()) {
                return false;
            }
        } while (eat(','));
        return eat('}') ? true : fail();
    }

    // One patch object. Parameter keys are read from "params" and, leniently, from the top level.
    bool patchObject(TinyVPatch& patch)
    {
        patch.setDefaults();
        bool any = false, named = false;
        if (!eat('{')) return fail();
        if (!eat('}')) {
            do {
                char key[48];
                if (!string(key, sizeof key) || !eat(':')) return fail();
                if (std::strcmp(key, "name") == 0 && peek('"')) {
                    char nm[64];
                    if (!string(nm, sizeof nm)) return false;
                    patch.setName(nm);
                    named = true;
                } else if (std::strcmp(key, "params") == 0 && peek('{')) {
                    if (!params(patch, any)) return false;
                } else {
                    const int id = findParam(key);
                    if (id >= 0 && !(kParams[id].flags & PF_NOT_IN_PATCH)) {
                        float v;
                        if (!paramValue(id, v)) return false;
                        patch.set(id, v);
                        any = true;
                    } else if (!skipValue()) {
                        return false;
                    }
                }
            } while (eat(','));
            if (!eat('}')) return fail();
        }
        return any || named;
    }

    int patchArray(TinyVPatch* out, int maxOut)
    {
        if (!eat('[')) { fail(); return -1; }
        int n = 0;
        if (eat(']')) return 0;
        do {
            if (peek('{') && n < maxOut) {
                const char* save = p;
                if (patchObject(out[n])) ++n;
                else if (error) return -1;
                else { p = save; if (!skipValue()) return -1; }
            } else if (!skipValue()) {
                return -1;
            }
        } while (eat(','));
        if (!eat(']')) { fail(); return -1; }
        return n;
    }
};

} // namespace

int writePatchJson(const TinyVPatch& patch, char* buf, int cap)
{
    Writer w(buf, cap);
    writePatch(w, patch);
    return w.finish();
}

int writeBankJson(const TinyVPatch* patches, int count, const char* bankName, char* buf, int cap)
{
    Writer w(buf, cap);
    w.put("{\"format\":\"tinyv-bank\",\"version\":1,\"name\":");
    w.str(bankName ? bankName : "TinyV Bank");
    w.put(",\"patches\":[");
    for (int i = 0; i < count && !w.bad; ++i) {
        if (i) w.put(",\n");
        writePatch(w, patches[i]);
    }
    w.put("]}");
    return w.finish();
}

int parsePatchesJson(const char* text, size_t len, TinyVPatch* out, int maxOut, char* bankName)
{
    if (!text || !out || maxOut <= 0) return -1;
    Parser ps{ text, text + len };
    if (bankName) bankName[0] = 0;
    if (ps.peek('[')) {
        const int n = ps.patchArray(out, maxOut);
        return n > 0 ? n : -1;
    }
    if (!ps.peek('{')) return -1;

    // Bank or single patch: decided by the keys present.
    const char* start = ps.p;
    ps.eat('{');
    int count = -1;
    char name[64] = { 0 };
    if (!ps.eat('}')) {
        do {
            char key[48];
            if (!ps.string(key, sizeof key) || !ps.eat(':')) return -1;
            if (std::strcmp(key, "patches") == 0 && ps.peek('[')) {
                count = ps.patchArray(out, maxOut);
                if (count < 0) return -1;
            } else if (std::strcmp(key, "name") == 0 && ps.peek('"')) {
                if (!ps.string(name, sizeof name)) return -1;
            } else if (!ps.skipValue()) {
                return -1;
            }
        } while (ps.eat(','));
        if (!ps.eat('}')) return -1;
    }
    if (count >= 0) {
        if (bankName) { std::strncpy(bankName, name, 32); bankName[32] = 0; }
        return count > 0 ? count : -1;
    }
    Parser single{ start, text + len };   // no "patches" key: the object is one patch
    return single.patchObject(out[0]) ? 1 : -1;
}

} // namespace tinyv
