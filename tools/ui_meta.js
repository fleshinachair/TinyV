// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// Keeps the generated tables in the two UI files in step with the engine.
//   node tools/ui_meta.js     rewrites, from build/chain_params.json and build/ui_hierarchy.json:
//       move/ui/index.html    the block between /*META-BEGIN*/ and /*META-END*/   (parameter rows)
//       move/ui.js            the block between /*PAGES-BEGIN*/ and /*PAGES-END*/ (OLED encoder pages)
// Both JSON files are written by scripts/test.sh (tests/test_move.cpp).
"use strict";
const fs = require("fs");
const path = require("path");

const SKIP = new Set(["preset", "bank"]);          // program selection is handled separately by the UI

function rows(chainParams) {
    const out = [];
    for (const p of chainParams) {
        if (SKIP.has(p.key)) continue;
        if (p.type === "enum") out.push([p.key, "e", 0, p.options.length - 1, p.default, p.options, ""]);
        else out.push([p.key, p.type === "int" ? "i" : "f", p.min, p.max, p.default, null, p.unit || ""]);
    }
    return out;
}

function block(chainParams) {
    const lines = rows(chainParams).map((r) => "  " + JSON.stringify(r));
    return "/*META-BEGIN*/\nconst META_ROWS = [\n" + lines.join(",\n") + "\n];\n/*META-END*/";
}

const RE = /\/\*META-BEGIN\*\/[\s\S]*?\/\*META-END\*\//;
const PAGES_RE = /\/\*PAGES-BEGIN\*\/[\s\S]*?\/\*PAGES-END\*\//;

// OLED value kinds: pct (0..99 over the range) | bi (-99..99) | val:<unit> | int | enum:<A|B|..>
function oledKind(p) {
  if (p.type === "enum") return "enum:" + p.options.join("|");
  if (p.type === "int") return "int";
  if (p.unit) return "val:" + p.unit;
  return p.min < 0 ? "bi" : "pct";
}

function pages(hier, chainParams) {
  const byKey = {};
  for (const p of chainParams) byKey[p.key] = p;
  const out = [];
  for (let n = 1; hier.levels["p" + n]; n++) {
    const lv = hier.levels["p" + n], label = {};
    for (const q of lv.params) label[q.key] = q.label;
    const knobs = lv.knobs.map((k) => {
      if (!k) return null;
      const p = byKey[k];
      if (!p) throw new Error("page " + lv.name + ": unknown key " + k);
      const lo = p.type === "enum" ? 0 : p.min, hi = p.type === "enum" ? p.options.length - 1 : p.max;
      return [k, label[k], lo, hi, oledKind(p)];
    });
    out.push({ name: lv.name, knobs });
  }
  return out;
}

function pagesBlock(hier, chainParams) {
  const lines = pages(hier, chainParams).map((pg) =>
    "    { name: " + JSON.stringify(pg.name) + ", knobs: [\n" +
    pg.knobs.map((k) => "        " + (k ? JSON.stringify(k) : "null")).join(",\n") + " ] }");
  return "/*PAGES-BEGIN*/\nconst PAGES = [\n" + lines.join(",\n") + "\n];\n/*PAGES-END*/";
}

if (require.main === module) {
    const root = path.join(__dirname, "..");
    const cp = JSON.parse(fs.readFileSync(path.join(root, "build", "chain_params.json"), "utf8"));
    const file = path.join(root, "move", "ui", "index.html");
    const html = fs.readFileSync(file, "utf8");
    if (!RE.test(html)) { console.error("META markers not found in " + file); process.exit(1); }
    fs.writeFileSync(file, html.replace(RE, () => block(cp)));
    console.log("updated " + rows(cp).length + " parameter rows in move/ui/index.html");
    const hier = JSON.parse(fs.readFileSync(path.join(root, "build", "ui_hierarchy.json"), "utf8"));
    const jsFile = path.join(root, "move", "ui.js");
    const js = fs.readFileSync(jsFile, "utf8");
    if (!PAGES_RE.test(js)) { console.error("PAGES markers not found in " + jsFile); process.exit(1); }
    fs.writeFileSync(jsFile, js.replace(PAGES_RE, () => pagesBlock(hier, cp)));
    console.log("updated " + pages(hier, cp).length + " pages in move/ui.js");
}

module.exports = { rows, block, RE, pages, pagesBlock, PAGES_RE, oledKind };
