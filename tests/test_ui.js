// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// Smoke test for the two UI files: move/ui/index.html (remote UI) and move/ui.js (Move OLED UI). No dependencies.
// Needs build/chain_params.json and build/ui_hierarchy.json (scripts/test.sh writes both before running this).
//   node tests/test_ui.js
"use strict";
const fs = require("fs");
const path = require("path");
const vm = require("vm");
const meta = require("../tools/ui_meta");

const root = path.join(__dirname, "..");
let failed = 0, passed = 0;
function check(cond, msg) {
    if (cond) { passed++; return; }
    failed++;
    console.error("FAIL: " + msg);
}
function eq(a, b, msg) { check(JSON.stringify(a) === JSON.stringify(b), msg + " (got " + JSON.stringify(a) + ", want " + JSON.stringify(b) + ")"); }

const read = (f) => fs.readFileSync(path.join(root, f), "utf8");
const chainParams = JSON.parse(read("build/chain_params.json"));
const hier = JSON.parse(read("build/ui_hierarchy.json"));
const html = read("move/ui/index.html");
const uiJs = read("move/ui.js");

// ---- both files carry the licence header ------------------------------------------------------------------------------
check(html.includes("SPDX-License-Identifier: GPL-3.0-only"), "index.html SPDX header");
check(uiJs.includes("SPDX-License-Identifier: GPL-3.0-only"), "ui.js SPDX header");

// ---- generated tables are current ---------------------------------------------------------------------------------------
console.log("== generated tables match the engine");
check(html.match(meta.RE)[0] === meta.block(chainParams), "index.html META block is stale - run: node tools/ui_meta.js");
check(uiJs.match(meta.PAGES_RE)[0] === meta.pagesBlock(hier, chainParams), "ui.js PAGES block is stale - run: node tools/ui_meta.js");

// ---- remote UI: every inline script compiles ------------------------------------------------------------------------------
console.log("== remote UI");
const scripts = [...html.matchAll(/<script(?![^>]*\bsrc=)[^>]*>([\s\S]*?)<\/script>/g)].map((m) => m[1]);
check(scripts.length >= 1, "inline script present");
for (const s of scripts) { try { new vm.Script(s); passed++; } catch (e) { failed++; console.error("FAIL: inline script does not compile: " + e.message); } }
check(/<script src="\/static\/schwung-remote-api\.js"><\/script>/.test(html), "loads /static/schwung-remote-api.js");
check(!/https?:\/\/[^"' )]*\.(js|css|woff2?|png|jpg)/i.test(html.replace(/<!--[\s\S]*?-->/g, "").replace(/xmlns='[^']*'/g, "")), "no external resources (the page must work offline on the Move network)");
check(!/novation|v-?station|focusrite/i.test(html.replace(/<!--[\s\S]*?-->/g, "").replace(/\.syx.*?json/g, "").replace(/K-Station \/ V-Station patch/g, "")), "no third-party branding in the page");

// pure block (layout tables, formatting, import protocol) runs without a DOM
const pure = html.slice(html.indexOf("/*PURE-BEGIN"), html.indexOf("/*PURE-END*/"));
const api = vm.runInNewContext(pure + "\n({ META, UI, walkItems, formatValue, parseProgram, voiceBits, importValues, IMPORT_MAX, IMPORT_CHUNK, IMPORT_MIN_LEN });",
    { btoa: (s) => Buffer.from(s, "binary").toString("base64"), String, Math, Array, Object, Error, parseInt });

// every engine parameter is on the page exactly once
const seen = {};
api.walkItems((it) => { seen[it.k] = (seen[it.k] || 0) + 1; });
for (const p of chainParams) {
    if (p.key === "preset" || p.key === "bank") continue;
    check(seen[p.key] === 1, "parameter '" + p.key + "' appears " + (seen[p.key] || 0) + " times in the remote UI (want 1)");
}
for (const k of Object.keys(seen)) check(api.META[k] !== undefined, "layout names unknown parameter '" + k + "'");
// LED selectors show every option of their parameter
api.walkItems((it) => {
    if (it.t !== "leds") return;
    const m = api.META[it.k];
    if (it.v) for (const v of it.v) check(v >= m.min && v <= m.max, it.k + ": LED value " + v + " outside " + m.min + ".." + m.max);
    else check(m.kind === "e", it.k + ": LED selector on a non-enum parameter");
});
api.walkItems((it) => { if (it.t === "select") check(api.META[it.k].kind === "e", it.k + ": select needs an enum"); });

// value text
const M = api.META;
eq(api.formatValue(M.cutoff, 0.65), "65", "unipolar float");
eq(api.formatValue(M.filter_env, 0.3), "+30", "bipolar float");
eq(api.formatValue(M.filter_env, -0.5), "-50", "bipolar negative");
eq(api.formatValue(M.filter_env, 0), "0", "bipolar zero");
eq(api.formatValue(M.osc1_oct, 1), "+1", "signed int");
eq(api.formatValue(M.osc1_cents, -12.34), "-12.3 ct", "unit float");
eq(api.formatValue(M.filter_type, 2), "HP", "enum");
eq(api.formatValue(M.osc1_pw, 0.5), "50", "range offset float");
eq(api.parseProgram("12 Fat Bass"), { n: 12, name: "Fat Bass" }, "program name");
eq(api.parseProgram("garbage"), { n: 0, name: "garbage" }, "program name without number");
eq(api.voiceBits("5"), [true, false, true, false, false, false, false, false], "voice mask");

// import protocol: base64 chunks, every value >= 256 characters, reassembles to the original bytes
const sample = Uint8Array.from({ length: 100000 }, (_, i) => (i * 37 + 11) & 255);
const vals = api.importValues("My|Bank/1.syx", sample, 3);
eq(vals.length, Math.ceil(Math.ceil(sample.length / 3) * 4 / api.IMPORT_CHUNK), "chunk count");
let joined = "";
vals.forEach((v, i) => {
    const m = /^(\d+)\/(\d+)\/(\d+)\/([^|]*)\|(.*)$/s.exec(v);
    check(m && +m[1] === i && +m[2] === vals.length && +m[3] === 3, "chunk " + i + " header carries the target bank");
    check(v.length >= api.IMPORT_MIN_LEN, "chunk " + i + " padded to >= 256 characters");
    check(m && !/[\/|]/.test(m[4]) && m[4] === "My_Bank_1.syx", "file name sanitised: " + (m && m[4]));
    joined += m[5].trimEnd();
});
check(Buffer.from(joined, "base64").equals(Buffer.from(sample)), "chunks reassemble to the original file");
const tiny = api.importValues("a.mid", Uint8Array.of(1, 2, 3));
eq(api.importValues("a.mid", Uint8Array.of(1), -5)[0].slice(0, 8), "0/1/0/a.", "a negative target means a new bank");
check(tiny.length === 1 && tiny[0].length >= 256 && tiny[0].startsWith("0/1/0/a.mid|AQID"), "small file is one padded chunk");
let threw = false; try { api.importValues("x", new Uint8Array(api.IMPORT_MAX + 1)); } catch (e) { threw = true; }
check(threw, "files over 512 KB are refused");
threw = false; try { api.importValues("x", new Uint8Array(0)); } catch (e) { threw = true; }
check(threw, "empty files are refused");

// ---- Move OLED UI --------------------------------------------------------------------------------------------------------
console.log("== OLED UI");
function boot(initial) {
    const store = Object.assign({ bank: "0", preset: "0", preset_count: "32", preset_name: "1 Test", bank_list: '[{"index":0,"label":"Factory (32)"}]' }, initial || {});
    const log = { sets: [], prints: [], rects: 0, clears: 0 };
    const ctx = {
        host_module_get_param: (k) => (store[k] === undefined ? "" : store[k]),
        host_module_set_param: (k, v) => { log.sets.push([k, v]); store[k] = String(v); },
        clear_screen: () => { log.clears++; log.prints.length = 0; },
        print: (x, y, s, c) => { log.prints.push([x, y, String(s), c]); },
        fill_rect: () => { log.rects++; },
        globalThis: null,
        console, Math, Number, String, Array, Object, JSON, parseFloat, isFinite,
    };
    ctx.globalThis = ctx;
    vm.createContext(ctx);
    vm.runInContext(uiJs, ctx);
    return { ctx, store, log, cc: (n, v) => ctx.onMidiMessageInternal([0xB0, n, v]) };
}
let d = boot();
check(typeof d.ctx.init === "function" && typeof d.ctx.tick === "function" && typeof d.ctx.onMidiMessageInternal === "function", "ui.js exports init/tick/onMidiMessageInternal");
d.store.cutoff = "0.65";
d.ctx.init(); d.ctx.tick();
check(d.log.prints.some((p) => p[2].indexOf("1/15 Main/Filter") === 0), "first page title drawn");
d.log.sets.length = 0;
d.cc(71, 4);                                           // encoder 1 = cutoff
check(d.log.sets.length === 1 && d.log.sets[0][0] === "cutoff" && parseFloat(d.log.sets[0][1]) > 0.65, "encoder 1 raises cutoff");
d.cc(63, 127); d.ctx.tick();                           // Right -> page 2
check(d.log.prints.some((p) => p[2].indexOf("2/15 Oscillators") === 0), "Right switches page");
d.cc(62, 127); d.cc(62, 127); d.ctx.tick();            // Left twice -> wraps to page 15
check(d.log.prints.some((p) => p[2].indexOf("15/15") === 0), "Left wraps to the last page");

// every page draws inside the 128x64 screen with no overlapping text columns
d = boot(); d.ctx.init();
for (let pg = 0; pg < 14; pg++) {
    d.ctx.tick(); d.ctx.tick();
    for (const p of d.log.prints) check(p[0] >= 0 && p[0] + p[2].length * 6 <= 128 && p[1] >= 0 && p[1] + 7 <= 64, "page " + (pg + 1) + ": '" + p[2] + "' at x=" + p[0] + " leaves the screen");
    const rows = {};
    for (const p of d.log.prints) { if (p[1] < 12 || p[1] > 50) continue; (rows[p[1]] = rows[p[1]] || []).push(p); }
    for (const y in rows) {
        const r = rows[y].sort((a, b) => a[0] - b[0]);
        for (let i = 1; i < r.length; i++) check(r[i - 1][0] + r[i - 1][2].length * 6 <= r[i][0], "page " + (pg + 1) + ": '" + r[i - 1][2] + "' overlaps '" + r[i][2] + "'");
    }
    d.cc(63, 127);
}

// jog wheel scrolls programs, jog click switches bank
d = boot(); d.ctx.init(); d.log.sets.length = 0;
d.cc(14, 1);
check(d.log.sets.some((s) => s[0] === "preset" && s[1] === "1"), "jog wheel loads the next program");
d.cc(14, 127);
check(d.log.sets.some((s) => s[0] === "preset" && s[1] === "0"), "jog wheel back");
d.log.sets.length = 0; d.cc(3, 127); d.ctx.tick();
check(!d.log.sets.some((s) => s[0] === "bank") && d.log.prints.some((p) => /No other bank/.test(p[2])), "jog click with no user bank says so");
d = boot({ bank_list: '[{"index":0,"label":"Factory (32)"},{"index":1,"label":"S2I Revival (400)"}]' });
d.ctx.init(); d.log.sets.length = 0;
d.cc(3, 127);
check(d.log.sets.some((s) => s[0] === "bank" && s[1] === "1"), "jog click switches to the Imported bank");
d.store.bank = "1"; d.store.preset_count = "400";
d.ctx.tick(); d.cc(14, 10);                            // fast spin jumps eight programs (bank state re-read first)
check(d.log.sets.some((s) => s[0] === "preset" && s[1] === "8"), "fast jog spin jumps eight programs in the imported bank");
check(d.log.prints.some((p) => /S2I Revival/.test(p[2])), "program list shows the bank name");

console.log((failed ? "FAILED: " : "ok: ") + passed + " checks passed" + (failed ? ", " + failed + " failed" : ""));
process.exit(failed ? 1 : 0);
