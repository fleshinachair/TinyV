/*
 * Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * TinyV - Move OLED UI (128x64, 1-bit). Fourteen pages of eight encoders (the page table below is generated from the
 * engine's parameter table by tools/ui_meta.js, so it always matches module.json).
 *
 *   Left/Right (CC 62/63) or Track buttons (CC 43..40) switch pages. Encoders 1-8 = CC 71-78 (relative).
 *   Jog wheel (CC 14) scrolls the programs of the current bank and loads each as you go.
 *   Jog click (CC 3) steps to the next bank with programs: Factory, then one bank per patch file found in the module's
 *   banks/ folder or created from the remote UI (without any user bank, the click just says so).
 *
 * Self-contained: only the documented host globals (clear_screen, print, fill_rect, host_module_get_param,
 * host_module_set_param) and no imports.
 *
 * Each knob entry: [key, label, min, max, kind] with kind  pct | bi | val:<unit> | int | enum:<A|B|..>  (null = empty).
 */
/*PAGES-BEGIN*/
const PAGES = [
    { name: "Main/Filter", knobs: [
        ["cutoff","Cutoff",0,1,"pct"],
        ["resonance","Reso",0,1,"pct"],
        ["filter_type","FType",0,2,"enum:LP|BP|HP"],
        ["filter_slope","Slope",0,1,"enum:12dB|24dB"],
        ["filter_env","FltEnv",-1,1,"bi"],
        ["key_track","KeyTrk",0,1,"pct"],
        ["drive","Drive",0,1,"pct"],
        ["volume","Volume",0,1,"pct"] ] },
    { name: "Oscillators", knobs: [
        ["osc1_wave","O1Wave",0,3,"enum:Sine|Tri|Saw|Pulse"],
        ["osc2_wave","O2Wave",0,3,"enum:Sine|Tri|Saw|Pulse"],
        ["osc3_wave","O3Wave",0,3,"enum:Sine|Tri|Saw|Pulse"],
        ["sync","Sync",0,1,"enum:Off|On"],
        ["osc2_semi","O2Semi",-12,12,"int"],
        ["osc2_cents","O2Fine",-50,50,"val:ct"],
        ["osc3_semi","O3Semi",-12,12,"int"],
        ["fm_amount","FM",0,1,"pct"] ] },
    { name: "Envelopes", knobs: [
        ["env1_attack","AAtk",0,1,"pct"],
        ["env1_decay","ADec",0,1,"pct"],
        ["env1_sustain","ASus",0,1,"pct"],
        ["env1_release","ARel",0,1,"pct"],
        ["env2_attack","MAtk",0,1,"pct"],
        ["env2_decay","MDec",0,1,"pct"],
        ["env2_sustain","MSus",0,1,"pct"],
        ["env2_release","MRel",0,1,"pct"] ] },
    { name: "LFOs", knobs: [
        ["lfo1_wave","L1Wave",0,4,"enum:Sine|Tri|Saw|Square|S&H"],
        ["lfo1_rate","L1Rate",0,1,"pct"],
        ["lfo1_sync","L1Sync",0,17,"enum:Off|1/32T|1/32|1/16T|1/16|1/8T|1/16D|1/8|1/4T|1/8D|1/4|1/2T|1/4D|1/2|1/2D|1 bar|2 bars|4 bars"],
        ["lfo1_delay","L1Dly",0,1,"pct"],
        ["lfo2_wave","L2Wave",0,4,"enum:Sine|Tri|Saw|Square|S&H"],
        ["lfo2_rate","L2Rate",0,1,"pct"],
        ["filter_lfo","FltLfo",-1,1,"bi"],
        ["osc1_pwm_lfo","O1PmLf",-1,1,"bi"] ] },
    { name: "FX", knobs: [
        ["dist_amount","Dist",0,1,"pct"],
        ["mod_mode","ModFX",0,2,"enum:Off|Chorus|Phaser"],
        ["mod_mix","ModMix",0,1,"pct"],
        ["delay_mix","DlyMix",0,1,"pct"],
        ["delay_sync","DlySync",0,17,"enum:Off|1/32T|1/32|1/16T|1/16|1/8T|1/16D|1/8|1/4T|1/8D|1/4|1/2T|1/4D|1/2|1/2D|1 bar|2 bars|4 bars"],
        ["delay_feedback","DlyFb",0,1,"pct"],
        ["reverb_mix","RevMix",0,1,"pct"],
        ["reverb_size","RevSize",0,1,"pct"] ] },
    { name: "Arp/Unison", knobs: [
        ["arp_on","Arp",0,1,"enum:Off|On"],
        ["arp_mode","ArpMode",0,6,"enum:Up|Down|Up/Down|Random|Played|Chord|Up/Down 2"],
        ["arp_octaves","ArpOct",1,4,"int"],
        ["arp_rate","ArpRate",0,16,"enum:1/32T|1/32|1/16T|1/16|1/8T|1/16D|1/8|1/4T|1/8D|1/4|1/2T|1/4D|1/2|1/2D|1 bar|2 bars|4 bars"],
        ["arp_gate","ArpGate",0.05,1,"pct"],
        ["unison","Unison",1,8,"int"],
        ["uni_detune","UniDet",0,1,"pct"],
        ["voice_mode","Mode",0,2,"enum:Poly|Mono|Legato"] ] },
    { name: "Mixer", knobs: [
        ["osc1_level","O1Lvl",0,1,"pct"],
        ["osc2_level","O2Lvl",0,1,"pct"],
        ["osc3_level","O3Lvl",0,1,"pct"],
        ["noise_level","Noise",0,1,"pct"],
        ["ring_level","Ring",0,1,"pct"],
        ["noise_type","NType",0,1,"enum:White|Pink"],
        ["fm_env","FMEnv",-1,1,"bi"],
        ["glide","Glide",0,1,"pct"] ] },
    { name: "Osc 1", knobs: [
        ["osc1_oct","O1Oct",-2,2,"int"],
        ["osc1_semi","O1Semi",-12,12,"int"],
        ["osc1_cents","O1Fine",-50,50,"val:ct"],
        ["osc1_pw","O1PW",0.02,0.98,"pct"],
        ["osc1_pwm_env","O1PmEn",-1,1,"bi"],
        ["osc1_lfo_pitch","O1LfoP",-1,1,"bi"],
        ["osc1_env_pitch","O1EnvP",-1,1,"bi"],
        ["rand_detune","RndDet",0,1,"pct"] ] },
    { name: "Osc 2", knobs: [
        ["osc2_oct","O2Oct",-2,2,"int"],
        ["osc2_pw","O2PW",0.02,0.98,"pct"],
        ["osc2_pwm_lfo","O2PmLf",-1,1,"bi"],
        ["osc2_pwm_env","O2PmEn",-1,1,"bi"],
        ["osc2_lfo_pitch","O2LfoP",-1,1,"bi"],
        ["osc2_env_pitch","O2EnvP",-1,1,"bi"],
        ["fm_attack","FMAtk",0,1,"pct"],
        ["fm_decay","FMDec",0,1,"pct"] ] },
    { name: "Osc 3", knobs: [
        ["osc3_oct","O3Oct",-2,2,"int"],
        ["osc3_cents","O3Fine",-50,50,"val:ct"],
        ["osc3_pw","O3PW",0.02,0.98,"pct"],
        ["osc3_pwm_lfo","O3PmLf",-1,1,"bi"],
        ["osc3_pwm_env","O3PmEn",-1,1,"bi"],
        ["osc3_lfo_pitch","O3LfoP",-1,1,"bi"],
        ["osc3_env_pitch","O3EnvP",-1,1,"bi"],
        ["fm_vel","FMVel",-1,1,"bi"] ] },
    { name: "Voice", knobs: [
        ["uni_spread","Spread",0,1,"pct"],
        ["glide_mode","GlMode",0,1,"enum:Exp|Linear"],
        ["glide_auto","AutoGl",0,1,"enum:Off|On"],
        ["drift","Drift",0,1,"pct"],
        ["bend_range","Bend",0,12,"int"],
        ["osc_reset","OscRst",0,15,"enum:Off|0deg|24deg|48deg|72deg|96deg|120deg|144deg|168deg|192deg|216deg|240deg|264deg|288deg|312deg|336deg"],
        ["wheel_vib","WhlVib",0,1,"pct"],
        ["wheel_cutoff","WhlCut",-1,1,"bi"] ] },
    { name: "Mod/Vel", knobs: [
        ["filter_vel","FltVel",0,1,"pct"],
        ["env1_vel","AVel",-1,1,"bi"],
        ["env2_vel","MVel",-1,1,"bi"],
        ["env1_trigger","ATrig",0,1,"enum:Single|Multi"],
        ["env2_trigger","MTrig",0,1,"enum:Single|Multi"],
        ["lfo1_keysync","L1Key",0,1,"enum:Off|On"],
        ["lfo2_keysync","L2Key",0,1,"enum:Off|On"],
        ["lfo2_sync","L2Sync",0,17,"enum:Off|1/32T|1/32|1/16T|1/16|1/8T|1/16D|1/8|1/4T|1/8D|1/4|1/2T|1/4D|1/2|1/2D|1 bar|2 bars|4 bars"] ] },
    { name: "FX Detail", knobs: [
        ["dist_type","DstType",0,1,"enum:Soft|Hard"],
        ["dist_tone","DstTone",0,1,"pct"],
        ["eq_low","EQLow",-12,12,"val:dB"],
        ["eq_high","EQHigh",-12,12,"val:dB"],
        ["mod_rate","ModRate",0,1,"pct"],
        ["mod_depth","ModDep",0,1,"pct"],
        ["mod_feedback","ModFb",0,1,"pct"],
        ["delay_time","DlyTime",0,1,"pct"] ] },
    { name: "Space/Pan", knobs: [
        ["delay_pingpong","PngPong",0,1,"enum:Off|On"],
        ["delay_damp","DlyDamp",0,1,"pct"],
        ["reverb_damp","RevDamp",0,1,"pct"],
        ["pan","Pan",-1,1,"bi"],
        ["autopan_depth","APDepth",0,1,"pct"],
        ["autopan_rate","APRate",0,1,"pct"],
        ["autopan_sync","APSync",0,17,"enum:Off|1/32T|1/32|1/16T|1/16|1/8T|1/16D|1/8|1/4T|1/8D|1/4|1/2T|1/4D|1/2|1/2D|1 bar|2 bars|4 bars"],
        ["lfo2_delay","L2Dly",0,1,"pct"] ] },
    { name: "FX More", knobs: [
        ["delay_ratio","DlyRat",0,11,"enum:1/1|4/3|3/4|3/2|2/3|2/1|1/2|3/1|1/3|4/1|1/4|1/Off"],
        ["delay_width","DlyWid",0,1,"pct"],
        null,
        null,
        null,
        null,
        null,
        null ] }
];
/*PAGES-END*/

const CC_KNOB_FIRST = 71;            // knobs 1-8 = CC 71..78
const CC_JOG = 14, CC_JOG_CLICK = 3, CC_LEFT = 62, CC_RIGHT = 63;
const CC_TRACK = [43, 42, 41, 40];   // Track 1..4 -> pages 1..4

let page = 0;
let dirty = true;
let ticks = 0;
let toast = "";
let toastTicks = 0;
const cache = {};
const accum = {};

function num(s, fallback) {
    const v = parseFloat(s);
    return Number.isFinite(v) ? v : fallback;
}

function getStr(key) {
    try { return String(host_module_get_param(key) || ""); } catch (e) { return ""; }
}

function readParam(key) {
    return num(getStr(key), cache[key] === undefined ? 0 : cache[key]);
}

function writeParam(key, v) {
    cache[key] = v;
    try { host_module_set_param(key, String(v)); } catch (e) { /* host not ready */ }
}

function syncPage() {
    for (const k of PAGES[page].knobs) if (k) cache[k[0]] = readParam(k[0]);
    dirty = true;
}

function showToast(text) {
    toast = text;
    toastTicks = 50;
    dirty = true;
}

function fit(text, width) { return text.length > width ? text.slice(0, width) : text; }

// Value text for a knob; `room` = characters left beside the label (a column holds 10).
function fmt(k, room) {
    const v = cache[k[0]] === undefined ? 0 : cache[k[0]];
    const kind = k[4];
    let s = "";
    if (kind === "pct") s = String(Math.round(Math.min(0.99, Math.max(0, (v - k[2]) / (k[3] - k[2]))) * 100));
    else if (kind === "bi") s = (v > 0.005 ? "+" : "") + String(Math.round(v * 99));
    else if (kind === "int") s = (k[2] < 0 && v > 0 ? "+" : "") + String(Math.round(v));
    else if (kind.indexOf("val:") === 0) s = (v > 0.05 ? "+" : "") + (Math.abs(v) < 10 ? v.toFixed(1) : v.toFixed(0));
    else if (kind.indexOf("enum:") === 0) {
        const names = kind.slice(5).split("|");
        s = names[Math.max(0, Math.min(names.length - 1, Math.round(v)))];
    }
    return fit(s, Math.max(2, room));
}

function turn(idx, delta) {
    const k = PAGES[page].knobs[idx];
    if (!k || delta === 0) return;
    const key = k[0], lo = k[2], hi = k[3], kind = k[4];
    let v = cache[key] === undefined ? readParam(key) : cache[key];
    if (kind === "int" || kind.indexOf("enum:") === 0) {
        accum[key] = (accum[key] || 0) + delta / 3;           // ~3 detents per step
        const steps = Math.trunc(accum[key]);
        if (steps === 0) return;
        accum[key] -= steps;
        v = Math.max(lo, Math.min(hi, Math.round(v) + steps));
    } else {
        const accel = Math.abs(delta) > 3 ? 3 : 1;
        v = Math.max(lo, Math.min(hi, v + delta * accel * (hi - lo) / 160));
    }
    writeParam(key, v);
    dirty = true;
}

// ---- programs and banks --------------------------------------------------------------------------------------------
let bank = 0;                            // 0 = Factory, 1.. = user banks
let bankCount = 1;                       // Factory plus the user banks
let bankNames = ["Factory"];             // display names, without the "(n)" size
let bankSizes = [32];
let presetCount = 32;
let presetSel = 0;
let listTicks = 0;                       // the name list stays on screen this long after the last scroll
const labels = {};                       // "<bank>:<index>" -> "<n> <name>"

function presetName() { return getStr("preset_name"); }

function loadBankState() {
    bank = Math.round(readParam("bank"));
    try {
        const list = JSON.parse(getStr("bank_list") || "[]");
        bankCount = Math.max(1, list.length);
        bankNames = list.map((b) => String(b.label || "").replace(/ \((\d+)\)$/, ""));
        bankSizes = list.map((b) => { const m = /\((\d+)\)$/.exec(String(b.label || "")); return m ? +m[1] : 0; });
    } catch (e) { bankCount = 1; bankNames = ["Factory"]; bankSizes = [32]; }
    const n = Math.round(readParam("preset_count"));
    if (n >= 0) presetCount = n;
    presetSel = Math.max(0, Math.min(presetCount - 1, Math.round(readParam("preset"))));
}

function bankLabel(b) { return bankNames[b] || (b === 0 ? "Factory" : "Bank " + b); }

function programLabel(i) {
    const key = bank + ":" + i;
    if (labels[key] === undefined) labels[key] = getStr("preset_name:" + i) || String(i + 1);
    return labels[key];
}

function scrollPrograms(steps) {
    if (!steps || presetCount <= 0) return;
    const next = Math.max(0, Math.min(presetCount - 1, presetSel + steps));
    if (next === presetSel) return;
    presetSel = next;
    writeParam("preset", presetSel);      // the DSP loads the program as soon as it is selected
    listTicks = 90;                       // ~1.5 s at the 60 Hz tick
    dirty = true;
}

function switchBank() {
    loadBankState();
    let next = -1;
    for (let i = 1; i <= bankCount; i++) {     // the next bank that has programs, wrapping through Factory
        const b = (bank + i) % bankCount;
        if (b !== bank && bankSizes[b] > 0) { next = b; break; }
    }
    if (next < 0) { showToast("No other bank"); return; }
    writeParam("bank", next);                 // the DSP loads the new bank's first program
    labelsReset();
    loadBankState();
    listTicks = 90;
    showToast("Bank: " + fit(bankLabel(bank), 14));
}

function labelsReset() { for (const k in labels) delete labels[k]; }

function drawProgramList() {
    const rows = 5, top = Math.max(0, Math.min(presetCount - rows, presetSel - 2));
    const count = presetCount > 0 ? String(presetSel + 1) + "/" + presetCount : "empty";
    print(0, 0, fit(bankLabel(bank), 14), 1);
    print(128 - 6 * count.length, 0, count, 1);
    fill_rect(0, 9, 128, 1, 1);
    for (let r = 0; r < rows && top + r < presetCount; r++) {
        const y = 12 + r * 9, i = top + r, text = fit(programLabel(i), 21);
        if (i === presetSel) { fill_rect(0, y - 1, 128, 9, 1); print(2, y, text, 0); }
        else print(2, y, text, 1);
    }
    fill_rect(0, 55, 128, 1, 1);
    print(0, 57, toastTicks > 0 ? toast : "click: bank", 1);
}

// ---- pages ---------------------------------------------------------------------------------------------------------
function setPage(p) {
    page = (p + PAGES.length) % PAGES.length;
    listTicks = 0;
    syncPage();
}

function draw() {
    clear_screen();
    if (listTicks > 0) { drawProgramList(); return; }
    const pg = PAGES[page];
    print(0, 0, fit((page + 1) + "/" + PAGES.length + " " + pg.name, 21), 1);
    fill_rect(0, 9, 128, 1, 1);
    for (let row = 0; row < 4; row++) {
        const y = 13 + row * 11;
        const left = pg.knobs[row], right = pg.knobs[row + 4];
        // two columns of 62 px (10 characters): the label on the left, the value right-aligned
        if (left) { const t = fmt(left, 10 - left[1].length); print(0, y, left[1], 1); print(62 - 6 * t.length, y, t, 1); }
        if (right) { const t = fmt(right, 10 - right[1].length); print(66, y, right[1], 1); print(128 - 6 * t.length, y, t, 1); }
    }
    fill_rect(0, 55, 128, 1, 1);
    print(0, 57, toastTicks > 0 ? toast : fit(bank > 0 ? "B" + bank + " " + presetName() : presetName(), 21), 1);
}

globalThis.init = function () {
    page = 0;
    labelsReset();
    loadBankState();
    syncPage();
};

globalThis.tick = function () {
    ticks++;
    if (toastTicks > 0 && --toastTicks === 0) dirty = true;
    if (listTicks > 0 && --listTicks === 0) dirty = true;
    if (ticks % 30 === 0) {                 // follow program loads / state restores
        if (listTicks === 0) {
            const b = bank;
            loadBankState();
            if (b !== bank) labelsReset();
        }
        syncPage();
    }
    if (dirty) { draw(); dirty = false; }
};

globalThis.onMidiMessageInternal = function (data) {
    const status = data[0] & 0xF0, d1 = data[1], d2 = data[2];
    if (status !== 0xB0) return;
    if (d1 >= CC_KNOB_FIRST && d1 < CC_KNOB_FIRST + 8) {
        turn(d1 - CC_KNOB_FIRST, d2 < 64 ? d2 : d2 - 128);
    } else if (d2 > 0 && d1 === CC_LEFT) {
        setPage(page - 1);
    } else if (d2 > 0 && d1 === CC_RIGHT) {
        setPage(page + 1);
    } else if (d2 > 0 && CC_TRACK.indexOf(d1) >= 0) {
        setPage(CC_TRACK.indexOf(d1));
    } else if (d1 === CC_JOG) {
        if (listTicks === 0) loadBankState();
        const delta = d2 < 64 ? d2 : d2 - 128;
        scrollPrograms((delta > 0 ? 1 : -1) * (Math.abs(delta) > 3 ? 8 : 1));   // a fast spin jumps eight programs
    } else if (d1 === CC_JOG_CLICK && d2 > 0) {
        switchBank();
    }
};

globalThis.onMidiMessageExternal = function () { /* notes go straight to the DSP */ };
