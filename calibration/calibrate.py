#!/usr/bin/env python3
# Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
# SPDX-License-Identifier: GPL-3.0-only
"""TinyV black-box acoustic calibration.

Compares TinyV renders (tools/tinyv_render) against reference recordings in calibration/ref/, using only the audio:
no binaries are inspected. The manifest calibration/tests.json lists every test.

  calibrate.py plan       write calibration/out/RENDER_GUIDE.md + one .mid per test (play these into the reference)
  calibrate.py measure    analyse every reference that exists and the matching TinyV render; report feature errors
  calibrate.py fit        for sweep tests, search the TinyV parameter value that matches each reference knob value,
                          iterating until the feature error converges; writes fit.json + CalibrationMaps.inc
  calibrate.py selftest   build synthetic "references" from TinyV with a hidden mapping and check that `fit`
                          recovers it (proves the analysers and the fitter work; needs no external audio)

Options: --only id1,id2  --ref-dir DIR  --out-dir DIR  --renderer PATH  --grid N  --iters N  --use-fit  -j N

Features (per analyser kind):
  spectrum  tilt_db_per_oct, centroid_ratio, h2_db, h3_db + multi-resolution log-spectral distance (lsd_db) to the ref
  filter    cutoff_hz (-3 dB vs. the open-filter render), slope_db_per_oct, peak_db, peak_hz
  drive     thd_db, crest_db, h3_db
  envelope  attack_ms (10-90 %), decay_t60_ms, release_t60_ms
  unison    sigma_cents (power-weighted detune spread), spread_cents, tune_cents, side_mid_db, corr
  modfx     mod_rate_hz, mod_depth_cents (instantaneous-frequency or spectral-centroid track)
  delay     delay_s, fb_db_per_repeat, hf_db_per_repeat, damp_hz (-3 dB corner of one feedback pass)
  reverb    rt60_s (Schroeder T20), edt_s, hf_rt_ratio
"""
import argparse
import concurrent.futures as cf
import hashlib
import json
import math
import os
import subprocess
import sys
import time
from pathlib import Path

import numpy as np
from scipy import signal
from scipy.io import wavfile

ROOT = Path(__file__).resolve().parent.parent
CAL = ROOT / "calibration"
EPS = 1e-20


# ----------------------------------------------------------------------------------------------------------------------
# audio helpers
def midi_to_hz(n):
    return 440.0 * 2.0 ** ((n - 69) / 12.0)


def note_number(s):
    if isinstance(s, int):
        return s
    s = str(s).strip()
    if s.lstrip("-").isdigit():
        return int(s)
    base = {"C": 0, "D": 2, "E": 4, "F": 5, "G": 7, "A": 9, "B": 11}[s[0].upper()]
    i = 1
    if i < len(s) and s[i] == "#":
        base += 1
        i += 1
    elif i < len(s) and s[i] == "b":
        base -= 1
        i += 1
    return (int(s[i:]) + 1) * 12 + base          # C4 = 60


def read_wav(path, sr_target):
    sr, x = wavfile.read(str(path))
    if x.dtype == np.int16:
        x = x.astype(np.float64) / 32768.0
    elif x.dtype == np.int32:                     # 24-bit files are returned left-justified in int32
        x = x.astype(np.float64) / 2147483648.0
    elif x.dtype == np.uint8:
        x = (x.astype(np.float64) - 128.0) / 128.0
    else:
        x = x.astype(np.float64)
    if x.ndim == 1:
        x = np.stack([x, x], axis=1)
    x = x[:, :2]
    if sr != sr_target:
        g = math.gcd(int(sr), int(sr_target))
        x = signal.resample_poly(x, sr_target // g, sr // g, axis=0)
    return x


def onset(x, sr, rel_db=-40.0):
    a = np.max(np.abs(x), axis=1)
    peak = a.max()
    if peak <= 0:
        return 0
    idx = int(np.argmax(a >= peak * 10 ** (rel_db / 20.0)))
    return max(idx - int(0.002 * sr), 0)


def rms(v):
    return float(np.sqrt(np.mean(v * v) + EPS))


def segment(mono, sr, t0, t1):
    a = max(int(t0 * sr), 0)
    b = min(int(t1 * sr), len(mono))
    return mono[a:b] if b > a + 16 else mono[a:a + 16]


def harmonic_db(seg, sr, f0, kmax=40, fmax=18000.0):
    """Peak magnitude (dB re. fundamental) of harmonics 1..k from a long Blackman-Harris FFT."""
    n = len(seg)
    nfft = 1 << int(math.ceil(math.log2(max(n, 2) * 2)))
    w = signal.windows.blackmanharris(n)
    X = np.abs(np.fft.rfft(seg * w, nfft))
    f = np.fft.rfftfreq(nfft, 1.0 / sr)
    out = []
    for k in range(1, kmax + 1):
        fk = k * f0
        if fk > min(fmax, 0.45 * sr):
            break
        band = (f > fk - 0.25 * f0) & (f < fk + 0.25 * f0)
        out.append(X[band].max() if band.any() else 0.0)
    out = np.array(out)
    return 20 * np.log10(out / (out[0] + EPS) + EPS)


def fit_slope(xv, yv):
    if len(xv) < 2:
        return float("nan")
    return float(np.polyfit(xv, yv, 1)[0])


# ----------------------------------------------------------------------------------------------------------------------
# analysers: f(x, sr, test, ctx) -> dict of scalar features. x is stereo, already trimmed to the onset.
def an_spectrum(x, sr, test, ctx):
    hold = test["notes"].get("hold", 1.0)
    mono = x.mean(axis=1)
    seg = segment(mono, sr, 0.2, max(hold - 0.05, 0.3))
    f0 = midi_to_hz(note_number(test["notes"].get("note", "C4")))
    h = harmonic_db(seg, sr, f0)
    k = np.arange(1, len(h) + 1)
    use = h > -80.0
    p = 10 ** (h / 10.0)
    return {
        "tilt_db_per_oct": fit_slope(np.log2(k[use]), h[use]),
        "centroid_ratio": float(np.sum(k * p) / np.sum(p)),
        "h2_db": float(h[1]) if len(h) > 1 else float("nan"),
        "h3_db": float(h[2]) if len(h) > 2 else float("nan"),
    }


def lsd_db(xa, xb, sr, test):
    """Multi-resolution log-spectral distance between the time-averaged spectra of two steady tones (dB).
    Averaging over the steady part makes it independent of oscillator start phase."""
    hold = test["notes"].get("hold", 1.0)
    a = segment(xa.mean(axis=1), sr, 0.2, max(hold - 0.05, 0.3))
    b = segment(xb.mean(axis=1), sr, 0.2, max(hold - 0.05, 0.3))
    n = min(len(a), len(b))
    a = a[:n] / rms(a[:n])
    b = b[:n] / rms(b[:n])
    vals = []
    for nfft in (256, 512, 1024, 2048, 4096):
        if n < 2 * nfft:
            continue
        f, pa = signal.welch(a, sr, window="hann", nperseg=nfft, noverlap=nfft * 3 // 4)
        _, pb = signal.welch(b, sr, window="hann", nperseg=nfft, noverlap=nfft * 3 // 4)
        band = (f >= 20) & (f <= 20000)
        la = 10 * np.log10(pa[band] + EPS)
        lb = 10 * np.log10(pb[band] + EPS)
        floor = max(la.max(), lb.max()) - 100.0
        la = np.maximum(la, floor)
        lb = np.maximum(lb, floor)
        vals.append(np.sqrt(np.mean((la - lb) ** 2)))
    return float(np.mean(vals)) if vals else float("nan")


def filter_psd(x, sr, test):
    hold = test["notes"].get("hold", 3.0)
    seg = segment(x.mean(axis=1), sr, 0.3, max(hold - 0.1, 0.5))
    return signal.welch(seg, sr, window="hann", nperseg=8192, noverlap=6144)


def an_filter(x, sr, test, ctx):
    norm = ctx.get("norm_psd")
    if norm is None:
        return {}
    f, p = filter_psd(x, sr, test)
    _, pn = norm
    grid = np.geomspace(25.0, 0.45 * sr, 320)
    H = np.empty_like(grid)
    for i, g in enumerate(grid):             # 1/6-octave smoothing of the power ratio
        band = (f >= g * 2 ** (-1 / 12)) & (f <= g * 2 ** (1 / 12))
        if not band.any():
            band = np.abs(f - g) == np.abs(f - g).min()
        H[i] = 10 * np.log10(np.sum(p[band]) / (np.sum(pn[band]) + EPS) + EPS)
    ipk = int(np.argmax(H))
    out = {"peak_db": float(H[ipk]), "peak_hz": float(grid[ipk])}
    # -3 dB point re. the open filter (unity passband), searching upward from the peak
    below = np.nonzero(H[ipk:] <= -3.0)[0]
    if len(below) == 0:
        out["cutoff_hz"] = float(grid[-1])
    else:
        j = ipk + int(below[0])
        if j == 0:
            out["cutoff_hz"] = float(grid[0])
        else:   # log-frequency interpolation between j-1 and j
            h0, h1 = H[j - 1], H[j]
            t = (h0 + 3.0) / (h0 - h1 + EPS)
            out["cutoff_hz"] = float(grid[j - 1] * (grid[j] / grid[j - 1]) ** np.clip(t, 0, 1))
    stop = (grid > out["cutoff_hz"]) & (H <= -12.0) & (H >= -45.0)
    out["slope_db_per_oct"] = fit_slope(np.log2(grid[stop]), H[stop]) if stop.sum() >= 5 else float("nan")
    return out


def an_drive(x, sr, test, ctx):
    hold = test["notes"].get("hold", 1.5)
    seg = segment(x.mean(axis=1), sr, 0.2, max(hold - 0.05, 0.3))
    f0 = midi_to_hz(note_number(test["notes"].get("note", "C3")))
    h = harmonic_db(seg, sr, f0, kmax=30)
    p = 10 ** (h / 10.0)
    return {
        "thd_db": float(10 * np.log10(np.sum(p[1:]) + EPS)) if len(p) > 1 else float("nan"),
        "crest_db": float(20 * np.log10(np.max(np.abs(seg)) / rms(seg))),
        "h3_db": float(h[2]) if len(h) > 2 else float("nan"),
    }


def amp_envelope(mono, sr, f0):
    """RMS envelope over two periods of f0 (min 1 ms), hop 0.1 ms. Returns (t, env_linear).
    A moving RMS of an exponential decay is the same exponential once the window has passed, so slopes stay exact."""
    win = max(int(sr * max(2.0 / f0, 0.001)), 8)
    hop = max(int(sr * 0.0001), 1)
    c = np.concatenate([[0.0], np.cumsum(mono * mono)])
    starts = np.arange(0, max(len(mono) - win, 1), hop)
    e = np.sqrt((c[starts + win] - c[starts]) / win)
    return (starts + win / 2) / sr, e


def t60_from(t, edb, start_idx, span=30.0, min_span=6.0):
    """Fit a line to the dB curve from 3 dB below the start level down to `span` dB lower (or the noise floor)."""
    if start_idx >= len(edb) - 4:
        return float("nan")
    l0 = edb[start_idx]
    floor = np.median(edb[-max(len(edb) // 50, 4):])
    lo = max(l0 - 3.0 - span, floor + 10.0)
    seg = np.arange(start_idx, len(edb))
    a = seg[edb[seg] <= l0 - 3.0]
    if len(a) == 0:
        return float("nan")
    i0 = a[0]
    b = seg[(seg > i0) & (edb[seg] <= lo)]
    i1 = b[0] if len(b) else len(edb) - 1
    if edb[i0] - edb[i1] < min_span or i1 - i0 < 4:
        return float("nan")
    s = fit_slope(t[i0:i1 + 1], edb[i0:i1 + 1])
    return float(-60.0 / s * 1000.0) if s < 0 else float("nan")


def an_envelope(x, sr, test, ctx):
    notes = test["notes"]
    hold = notes.get("hold", 1.0)
    f0 = midi_to_hz(note_number(notes.get("note", "C4")))
    t, e = amp_envelope(x.mean(axis=1), sr, f0)
    pk = e.max() + EPS
    edb = 20 * np.log10(e / pk + 1e-9)
    in_hold = t < hold
    eh = e[in_hold] if in_hold.any() else e
    i10 = int(np.argmax(eh >= 0.1 * eh.max()))
    i90 = int(np.argmax(eh >= 0.9 * eh.max()))
    out = {"attack_ms": float((t[i90] - t[i10]) * 1000.0)}
    ipk = int(np.argmax(eh))
    hold_end = int(np.searchsorted(t, hold))
    out["decay_t60_ms"] = t60_from(t[:hold_end], edb[:hold_end], ipk) if hold_end > ipk + 8 else float("nan")
    rel = int(np.searchsorted(t, hold + 0.002))
    out["release_t60_ms"] = t60_from(t, edb, rel) if rel < len(t) - 8 else float("nan")
    return out


def an_unison(x, sr, test, ctx):
    notes = test["notes"]
    hold = notes.get("hold", 3.0)
    f0 = midi_to_hz(note_number(notes.get("note", "C4")))
    L = segment(x[:, 0], sr, 0.5, max(hold - 0.1, 0.8))
    R = segment(x[:, 1], sr, 0.5, max(hold - 0.1, 0.8))
    mono = L + R

    def moments(sig):
        n = len(sig)
        nfft = 1 << int(math.ceil(math.log2(n * 8)))
        X = np.abs(np.fft.rfft(sig * signal.windows.hann(n), nfft)) ** 2
        f = np.fft.rfftfreq(nfft, 1.0 / sr)
        band = (f > f0 * 2 ** (-150 / 1200)) & (f < f0 * 2 ** (150 / 1200))
        c = 1200 * np.log2(f[band] / f0)
        p = X[band]
        mu = np.sum(c * p) / (np.sum(p) + EPS)
        var = np.sum((c - mu) ** 2 * p) / (np.sum(p) + EPS)
        return c, p, mu, var

    c, p, mu, var = moments(mono)
    tt = np.arange(len(mono)) / sr
    _, _, _, var0 = moments(np.sin(2 * np.pi * f0 * tt))       # the window's own spread
    pdb = 10 * np.log10(p / (p.max() + EPS) + EPS)
    pk = signal.find_peaks(pdb, height=-30.0)[0]
    side = rms(L - R) ** 2
    mid = rms(L + R) ** 2
    corr = float(np.corrcoef(L, R)[0, 1]) if rms(L) > 1e-9 and rms(R) > 1e-9 else 1.0
    return {
        "sigma_cents": float(math.sqrt(max(var - var0, 0.0))),
        "spread_cents": float(c[pk].max() - c[pk].min()) if len(pk) > 1 else 0.0,
        "tune_cents": float(mu),
        "side_mid_db": float(max(10 * np.log10(side / (mid + EPS) + EPS), -60.0)),
        "corr": corr,
    }


def mod_track(x, sr, test, rate=200.0):
    notes = test["notes"]
    hold = notes.get("hold", 10.0)
    if test.get("track") == "centroid":
        seg = segment(x.mean(axis=1), sr, 0.5, max(hold - 0.1, 1.0))
        hop = int(sr / 100)
        f, _, Z = signal.stft(seg, sr, nperseg=2048, noverlap=2048 - hop)
        P = np.abs(Z) ** 2
        band = (f > 50) & (f < 16000)
        cen = np.sum(f[band, None] * P[band], axis=0) / (np.sum(P[band], axis=0) + EPS)
        tr = 1200 * np.log2(cen + EPS)
        k = 9                                       # 90 ms moving average: noise sources make a jittery centroid
        tr = np.convolve(tr, np.ones(k) / k, mode="valid") if len(tr) > 4 * k else tr
        return tr, 100.0
    f0 = midi_to_hz(note_number(notes.get("note", "C5")))
    seg = segment(x[:, 0], sr, 0.5, max(hold - 0.1, 1.0))
    sos = signal.butter(4, [0.7 * f0, 1.4 * f0], btype="bandpass", fs=sr, output="sos")
    y = signal.sosfiltfilt(sos, seg)
    ph = np.unwrap(np.angle(signal.hilbert(y)))
    inst = np.diff(ph) * sr / (2 * np.pi)
    blk = int(sr / rate)
    nb = len(inst) // blk
    tr = inst[:nb * blk].reshape(nb, blk).mean(axis=1)
    tr = tr[2:-2] if len(tr) > 8 else tr
    return 1200 * np.log2(np.maximum(tr, 1.0) / f0), rate


def periodicity_hz(tracks, fs, fmax=20.0):
    """Repetition rate of a set of equally sampled tracks: the summed normalised autocorrelation, taking the first
    peak within 85 % of the highest one (as in pitch detection, so multiples of the period are not chosen)."""
    acc = None
    for tr in tracks:
        d = signal.detrend(np.asarray(tr, dtype=np.float64))
        sd = d.std()
        if sd <= 1e-12:
            continue
        d = d / sd
        n = len(d)
        nfft = 1 << int(math.ceil(math.log2(2 * n)))
        F = np.fft.rfft(d, nfft)
        r = np.fft.irfft(F * np.conj(F), nfft)[:n] / (n - np.arange(n))
        acc = r if acc is None else acc + r
    if acc is None:
        return float("nan")
    lo = max(int(fs / fmax), 1)
    hi = int(len(acc) * 0.6)
    if hi <= lo + 2:
        return float("nan")
    seg = acc[lo:hi]
    pk = signal.find_peaks(seg)[0]
    if len(pk) == 0:
        return float("nan")
    hmax = seg[pk].max()
    if hmax <= 0.25 * acc[0]:
        return float("nan")
    j = pk[np.argmax(seg[pk] >= 0.85 * hmax)]
    off = 0.0
    if 0 < j < len(seg) - 1:                        # parabolic refinement of the lag
        a, b, c = seg[j - 1], seg[j], seg[j + 1]
        den = a - 2 * b + c
        off = 0.5 * (a - c) / den if den != 0 else 0.0
    return float(fs / (lo + j + off))


def an_modfx(x, sr, test, ctx):
    tr, fs = mod_track(x, sr, test)
    if len(tr) < 16:
        return {}
    tracks = [tr]
    if test.get("track") != "centroid":            # chorus: amplitude envelopes of both sides repeat with the LFO too
        hold = test["notes"].get("hold", 10.0)
        blk = int(sr / fs)
        for ch in (0, 1):
            seg = segment(x[:, ch], sr, 0.5, max(hold - 0.1, 1.0))
            nb = len(seg) // blk
            env = np.sqrt((seg[:nb * blk].reshape(nb, blk) ** 2).mean(axis=1))
            tracks.append(env[2:-2] if len(env) > 8 else env)
        m = min(len(t) for t in tracks)
        tracks = [t[:m] for t in tracks]
    return {
        "mod_rate_hz": periodicity_hz(tracks, fs),
        "mod_depth_cents": float((np.percentile(tr, 95) - np.percentile(tr, 5)) / 2.0),
    }


def an_delay(x, sr, test, ctx):
    mono = x.mean(axis=1)
    hop = int(sr * 0.001)
    c = np.concatenate([[0.0], np.cumsum(mono * mono)])
    win = int(sr * 0.002)
    starts = np.arange(0, len(mono) - win, hop)
    env = (c[starts + win] - c[starts]) / win
    t = starts / sr
    look = (t > 0.03) & (t < 2.0)
    if not look.any() or env[look].max() <= 0:
        return {}
    T = float(t[look][np.argmax(env[look])])
    energies, hf, spectra = [], [], []
    k = 1
    while True:
        tc = k * T
        a, b = int((tc - 0.012) * sr), int((tc + 0.012) * sr)
        if b + int(0.03 * sr) >= len(mono) or k > 40:
            break
        pk = a + int(np.argmax(np.abs(mono[a:b])))          # follow small timing drift
        w = mono[max(pk - int(0.005 * sr), 0):pk + int(0.025 * sr)]
        e = float(np.sum(w * w))
        if not energies or e > energies[0] * 1e-8:
            energies.append(e)
            P = np.abs(np.fft.rfft(w * signal.windows.hann(len(w)), 4096)) ** 2
            f = np.fft.rfftfreq(4096, 1.0 / sr)
            hf.append(10 * np.log10(np.sum(P[f > 4000]) / (np.sum(P[(f > 200) & (f < 1500)]) + EPS) + EPS))
            spectra.append(P)
        else:
            break
        T = pk / sr / k if k == 1 else T
        k += 1
    ks = np.arange(1, len(energies) + 1)
    edb = 10 * np.log10(np.array(energies) + EPS)
    damp_hz = float("nan")
    if len(spectra) >= 2:                           # one pass through the feedback loop: echo 2 / echo 1
        f = np.fft.rfftfreq(4096, 1.0 / sr)
        grid = np.geomspace(150.0, 0.45 * sr, 200)
        ratio = np.array([10 * np.log10(np.sum(spectra[1][(f >= g / 1.12) & (f <= g * 1.12)]) /
                                        (np.sum(spectra[0][(f >= g / 1.12) & (f <= g * 1.12)]) + EPS) + EPS)
                          for g in grid])
        ratio -= np.median(ratio[(grid >= 150) & (grid <= 600)])
        below = np.nonzero(ratio <= -3.0)[0]
        damp_hz = float(grid[below[0]]) if len(below) else float(grid[-1])
    return {
        "delay_s": T,
        "damp_hz": damp_hz,
        "fb_db_per_repeat": fit_slope(ks, edb) if len(ks) >= 2 else -80.0,
        "hf_db_per_repeat": fit_slope(ks, np.array(hf)) if len(ks) >= 2 else float("nan"),
    }


def schroeder_rt(sig, sr):
    e = np.cumsum((sig * sig)[::-1])[::-1]
    if e[0] <= 0:
        return float("nan"), float("nan")
    d = 10 * np.log10(e / e[0] + EPS)
    t = np.arange(len(d)) / sr

    def at(level):
        i = np.nonzero(d <= level)[0]
        return t[i[0]] if len(i) else None

    t5, t25, t15, t10 = at(-5.0), at(-25.0), at(-15.0), at(-10.0)
    rt = 3.0 * (t25 - t5) if (t5 is not None and t25 is not None) else (
        6.0 * (t15 - t5) if (t5 is not None and t15 is not None) else float("nan"))
    edt = 6.0 * t10 if t10 is not None else float("nan")
    return float(rt), float(edt)


def an_reverb(x, sr, test, ctx):
    hold = test["notes"].get("hold", 0.01)
    mono = x.mean(axis=1)
    start = int((hold + 0.03) * sr)                     # skip the dry click
    tail = mono[start:]
    rt, edt = schroeder_rt(tail, sr)
    lo = signal.sosfiltfilt(signal.butter(4, [300, 1000], btype="bandpass", fs=sr, output="sos"), tail)
    hi = signal.sosfiltfilt(signal.butter(4, [3000, 8000], btype="bandpass", fs=sr, output="sos"), tail)
    rlo, _ = schroeder_rt(lo, sr)
    rhi, _ = schroeder_rt(hi, sr)
    return {"rt60_s": rt, "edt_s": edt, "hf_rt_ratio": float(rhi / rlo) if rlo and rlo > 0 else float("nan")}


ANALYSERS = {"spectrum": an_spectrum, "filter": an_filter, "drive": an_drive, "envelope": an_envelope,
             "unison": an_unison, "modfx": an_modfx, "delay": an_delay, "reverb": an_reverb}


# ----------------------------------------------------------------------------------------------------------------------
# rendering
class Renderer:
    def __init__(self, exe, manifest, out_dir):
        self.exe = Path(exe)
        self.m = manifest
        self.sr = int(manifest.get("sample_rate", 48000))
        self.cache = Path(out_dir) / "cache"
        self.cache.mkdir(parents=True, exist_ok=True)
        self.count = 0

    @staticmethod
    def fmt(v):
        if isinstance(v, bool):
            return "On" if v else "Off"
        if isinstance(v, float):
            return repr(round(v, 7))
        return str(v)

    def args_for(self, test, overrides, bits=32):
        params = dict(self.m.get("base", {}))
        params.update(test.get("set", {}))
        params.update(overrides or {})
        n = test["notes"]
        a = ["--sr", str(self.sr), "--bpm", str(self.m.get("bpm", 120)), "--bits", str(bits), "-q",
             "--vel", str(n.get("vel", 100)), "--hold", str(n.get("hold", 1.0)), "--tail", str(n.get("tail", 0.5))]
        if "seq" in n:
            a += ["--seq", n["seq"]]
        elif "chord" in n:
            a += ["--chord", n["chord"]]
        else:
            a += ["--note", str(n.get("note", "C4"))]
        for k in sorted(params):
            a += ["--set", f"{k}={self.fmt(params[k])}"]
        return a

    def render(self, test, overrides=None, dest=None, bits=32):
        args = self.args_for(test, overrides, bits)
        key = hashlib.sha1((" ".join(args) + "|" + str(self.exe.stat().st_mtime)).encode()).hexdigest()[:20]
        path = Path(dest) if dest else self.cache / f"{key}.wav"
        if dest is None and path.exists():
            return path
        r = subprocess.run([str(self.exe)] + args + ["-o", str(path)], capture_output=True, text=True)
        if r.returncode != 0:
            raise RuntimeError(f"tinyv_render failed ({r.returncode}): {r.stderr.strip()}\n  args: {' '.join(args)}")
        self.count += 1
        return path


def find_renderer(arg):
    if arg:
        return Path(arg)
    for name in ("tinyv_render.exe", "tinyv_render"):
        p = ROOT / "build" / name
        if p.exists():
            return p
    sys.exit("tinyv_render not found: run scripts/test.sh (it builds build/tinyv_render) or pass --renderer")


# ----------------------------------------------------------------------------------------------------------------------
# calibration logic
class Calibrator:
    def __init__(self, args):
        self.args = args
        self.manifest = json.loads(Path(args.manifest).read_text())
        self.sr = int(self.manifest.get("sample_rate", 48000))
        self.ref_dir = Path(args.ref_dir)
        self.out_dir = Path(args.out_dir)
        self.out_dir.mkdir(parents=True, exist_ok=True)
        self.tests = self.manifest["tests"]
        self.by_id = {t["id"]: t for t in self.tests}
        self.only = set(args.only.split(",")) if args.only else None
        self.renderer = None
        self.norm_cache = {}

    def get_renderer(self):
        if self.renderer is None:
            self.renderer = Renderer(find_renderer(self.args.renderer), self.manifest, self.out_dir)
        return self.renderer

    def selected(self):
        for t in self.tests:
            if self.only is None or t["id"] in self.only:
                yield t

    def load(self, path):
        x = read_wav(path, self.sr)
        return x[onset(x, self.sr):]

    def ctx_for(self, test, side):
        """Context for an analyser; side is 'ref' or 'tinyv' (filter tests need the matching open-filter render)."""
        ctx = {}
        if test["kind"] == "filter" and test.get("role") != "norm":
            nid = test.get("norm")
            key = (nid, side)
            if key not in self.norm_cache:
                nt = self.by_id[nid]
                if side == "ref":
                    p = self.ref_dir / nt["ref"]
                    self.norm_cache[key] = filter_psd(self.load(p), self.sr, nt) if p.exists() else None
                else:
                    p = self.get_renderer().render(nt)
                    self.norm_cache[key] = filter_psd(self.load(p), self.sr, nt)
            ctx["norm_psd"] = self.norm_cache[key]
        return ctx

    def analyse(self, test, x, side):
        return ANALYSERS[test["kind"]](x, self.sr, test, self.ctx_for(test, side))

    def tinyv_features(self, test, overrides):
        x = self.load(self.get_renderer().render(test, overrides))
        return self.analyse(test, x, "tinyv"), x

    @staticmethod
    def sweep_range(test):
        return test["sweep"].get("range", [0.0, 1.0])

    def linear_value(self, test, v):
        lo, hi = self.sweep_range(test)
        return lo + (hi - lo) * v / 127.0

    def ref_points(self, test):
        sw = test["sweep"]
        for v in sw["values"]:
            yield v, self.ref_dir / sw["ref"].format(v=v)

    # ---- measure -----------------------------------------------------------------------------------------------------
    def measure(self):
        fitted = {}
        fit_path = self.out_dir / "fit.json"
        if self.args.use_fit and fit_path.exists():
            fitted = json.loads(fit_path.read_text())
        report, missing = [], []
        for t in self.selected():
            if t.get("role") == "norm":
                continue
            if "sweep" in t:
                param = t["sweep"]["param"]
                for v, p in self.ref_points(t):
                    if not p.exists():
                        missing.append(p.name)
                        continue
                    pv = self.linear_value(t, v)
                    if t["id"] in fitted:
                        pv = float(np.interp(v, range(128), fitted[t["id"]]["table128"]))
                    report.append(self.compare(t, p, {param: pv}, f"{t['id']}@{v}"))
            else:
                p = self.ref_dir / t["ref"]
                if not p.exists():
                    missing.append(p.name)
                    continue
                report.append(self.compare(t, p, {}, t["id"]))
        self.write_report(report, missing, "measure")
        return 0

    def compare(self, test, ref_path, overrides, label):
        xr = self.load(ref_path)
        fr = self.analyse(test, xr, "ref")
        ft, xt = self.tinyv_features(test, overrides)
        row = {"test": label, "kind": test["kind"], "overrides": overrides, "ref": fr, "tinyv": ft, "delta": {}}
        for k in fr:
            if k in ft and np.isfinite(fr[k]) and np.isfinite(ft[k]):
                row["delta"][k] = ft[k] - fr[k]
        if test["kind"] == "spectrum":
            row["lsd_db"] = lsd_db(xr, xt, self.sr, test)
        return row

    # ---- fit -----------------------------------------------------------------------------------------------------------
    def transform(self, test, y):
        if y is None or not np.isfinite(y):
            return float("nan")
        return math.log(max(y, 1e-9)) if test["sweep"].get("log") else float(y)

    def tol(self, test):
        return test["sweep"].get("tol", 0.01 if test["sweep"].get("log") else 0.1)

    def feature_at(self, test, pv):
        f, _ = self.tinyv_features(test, {test["sweep"]["param"]: float(pv)})
        return f.get(test["sweep"]["feature"], float("nan"))

    def fit_test(self, test, ref_features):
        """ref_features: list of (v, feature or None). Returns the fit record for this test."""
        sw = test["sweep"]
        lo, hi = self.sweep_range(test)
        grid = np.linspace(lo, hi, self.args.grid)
        with cf.ThreadPoolExecutor(max_workers=self.args.jobs) as ex:   # renders run in parallel
            list(ex.map(lambda pv: self.get_renderer().render(test, {sw["param"]: float(pv)}), grid))
        gy = np.array([self.transform(test, self.feature_at(test, pv)) for pv in grid])
        tol = self.tol(test)
        points, prev = [], None
        for v, yref in ref_features:
            rec = {"v": v, "ref": yref}
            target = self.transform(test, yref) if yref is not None else float("nan")
            if not np.isfinite(target):
                rec["status"] = "no_ref" if yref is None else "nan_ref"
                points.append(rec)
                continue
            prior = prev if prev is not None else self.linear_value(test, v)
            # brackets on the grid that contain the target; choose the one nearest the prior (keeps the map monotone)
            br = []
            for i in range(len(grid) - 1):
                a, b = gy[i], gy[i + 1]
                if np.isfinite(a) and np.isfinite(b) and min(a, b) <= target <= max(a, b):
                    br.append(i)
            if br:
                i = min(br, key=lambda j: abs(0.5 * (grid[j] + grid[j + 1]) - prior))
                pa, pb, fa, fb = grid[i], grid[i + 1], gy[i], gy[i + 1]
                lo_p, hi_p = min(pa, pb), max(pa, pb)
                pv, fv, it = pa, fa, 0
                if abs(fa - target) <= tol or abs(fb - target) <= tol:     # a grid point already matches
                    pv, fv = (pa, fa) if abs(fa - target) <= abs(fb - target) else (pb, fb)
                else:
                    for it in range(1, self.args.iters + 1):     # Illinois-damped regula falsi on g = f - target
                        ga, gb = fa - target, fb - target
                        pv = 0.5 * (pa + pb) if gb == ga else (pa * gb - pb * ga) / (gb - ga)
                        pv = float(np.clip(pv, lo_p, hi_p))
                        fv = self.transform(test, self.feature_at(test, pv))
                        if not np.isfinite(fv) or abs(fv - target) <= tol:
                            break
                        if (fv - target) * gb < 0:
                            pa, fa = pb, fb
                        else:
                            fa = target + 0.5 * ga
                        pb, fb = pv, fv
                rec.update(status="ok" if np.isfinite(fv) and abs(fv - target) <= tol else "not_converged",
                           value=pv, iterations=it)
            else:
                finite = np.isfinite(gy)
                j = int(np.nanargmin(np.where(finite, np.abs(gy - target), np.inf)))
                pv = float(grid[j])
                fv = gy[j]
                rec.update(status="out_of_range", value=pv, iterations=0,
                           tinyv_range=[float(np.nanmin(gy)), float(np.nanmax(gy))])
            back = (lambda z: math.exp(z)) if sw.get("log") else (lambda z: z)
            rec["tinyv"] = back(fv) if np.isfinite(fv) else None
            rec["error"] = float(fv - target) if np.isfinite(fv) else None
            prev = rec["value"]
            points.append(rec)
        ok = [(p["v"], p["value"]) for p in points if "value" in p]
        table = np.interp(np.arange(128), [a for a, _ in ok], [b for _, b in ok]).tolist() if ok else None
        return {"param": sw["param"], "feature": sw["feature"], "log": bool(sw.get("log")), "points": points,
                "table128": table, "grid": grid.tolist(),
                "grid_feature": [None if not np.isfinite(g) else (math.exp(g) if sw.get("log") else g) for g in gy]}

    def fit(self):
        results, missing = {}, []
        for t in self.selected():
            if "sweep" not in t:
                continue
            refs = []
            for v, p in self.ref_points(t):
                if p.exists():
                    refs.append((v, self.analyse(t, self.load(p), "ref").get(t["sweep"]["feature"])))
                else:
                    missing.append(p.name)
            if not any(y is not None for _, y in refs):
                continue
            t0 = time.time()
            results[t["id"]] = self.fit_test(t, refs)
            results[t["id"]]["seconds"] = round(time.time() - t0, 2)
            self.print_fit(t["id"], results[t["id"]])
        (self.out_dir / "fit.json").write_text(json.dumps(results, indent=1))
        self.write_inc(results)
        if missing:
            print(f"\n{len(missing)} reference file(s) missing (see `calibrate.py plan`), e.g. {', '.join(missing[:4])}")
        print(f"\nwrote {self.out_dir / 'fit.json'} and {self.out_dir / 'CalibrationMaps.inc'}"
              f"  ({self.get_renderer().count if self.renderer else 0} TinyV renders)")
        return results

    @staticmethod
    def print_fit(tid, r):
        print(f"\n[{tid}] fit {r['param']} to match {r['feature']}")
        print("     v   reference      tinyv   param  status")
        for p in r["points"]:
            if "value" not in p:
                print(f"  {p['v']:4d}   {p['status']}")
                continue
            ref = f"{p['ref']:.4g}" if p["ref"] is not None else "-"
            tv = f"{p['tinyv']:.4g}" if p.get("tinyv") is not None else "-"
            extra = ""
            if p["status"] == "out_of_range":
                lo, hi = p["tinyv_range"]
                if r["log"]:
                    lo, hi = math.exp(lo), math.exp(hi)
                extra = f"  (TinyV reaches {lo:.4g}..{hi:.4g}: change the DSP constant, not the map)"
            print(f"  {p['v']:4d}  {ref:>10}  {tv:>9}  {p['value']:.4f}  {p['status']}{extra}")

    def write_inc(self, results):
        lines = ["// Generated by calibration/calibrate.py fit - black-box measured knob maps (reference value 0..127",
                 "// -> TinyV plain parameter value). Review before wiring into presets/VStationImporter.cpp.",
                 "// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only", "#pragma once", ""]
        for tid, r in results.items():
            if not r["table128"]:
                continue
            name = "kCal_" + "".join(ch if ch.isalnum() else "_" for ch in tid)
            vals = ", ".join(f"{v:.5f}f" for v in r["table128"])
            lines.append(f"// {tid}: {r['param']} matched on {r['feature']}")
            lines.append(f"constexpr float {name}[128] = {{ {vals} }};")
            lines.append("")
        (self.out_dir / "CalibrationMaps.inc").write_text("\n".join(lines))

    # ---- reporting -----------------------------------------------------------------------------------------------------
    def write_report(self, rows, missing, mode):
        out = self.out_dir / "report.json"
        out.write_text(json.dumps({"mode": mode, "rows": rows, "missing": missing}, indent=1, default=float))
        md = ["# TinyV calibration report", "", f"Mode: {mode}. Positive delta = TinyV higher than the reference.", ""]
        for r in rows:
            md.append(f"## {r['test']} ({r['kind']})")
            if "lsd_db" in r:
                md.append(f"- multi-resolution log-spectral distance: **{r['lsd_db']:.2f} dB**")
            for k, v in r["ref"].items():
                tv = r["tinyv"].get(k)
                d = r["delta"].get(k)
                md.append(f"- {k}: ref {v:.4g}, TinyV {tv:.4g}" + (f", delta {d:+.4g}" if d is not None else "")
                          if tv is not None and np.isfinite(v) else f"- {k}: ref {v}, TinyV {tv}")
            md.append("")
        if missing:
            md += ["## Missing reference files", ""] + [f"- {m}" for m in missing]
        (self.out_dir / "report.md").write_text("\n".join(md))
        for r in rows:
            parts = [f"lsd {r['lsd_db']:.2f} dB"] if "lsd_db" in r else []
            parts += [f"{k} {d:+.3g}" for k, d in r["delta"].items()]
            print(f"{r['test']:28s} " + ", ".join(parts))
        print(f"\n{len(rows)} comparisons, {len(missing)} reference files missing -> {self.out_dir / 'report.md'}")

    # ---- plan ------------------------------------------------------------------------------------------------------------
    def plan(self):
        mid = self.out_dir / "midi"
        mid.mkdir(parents=True, exist_ok=True)
        bpm = float(self.manifest.get("bpm", 120))
        md = ["# Reference render guide", "",
              "Black-box calibration: record the reference instrument's audio output only. Keep the files in",
              "`calibration/ref/` (git-ignored; never commit them).", "",
              f"**Every test:** {self.manifest.get('reference_base', '')}", "",
              f"Tempo {bpm:g} BPM. Play the matching `.mid` from `calibration/out/midi/` (C4 = MIDI 60) and render to",
              "the file name shown. For sweeps, render one file per knob value v (0-127 scale), keeping everything else fixed.",
              ""]
        for t in self.tests:
            if self.only and t["id"] not in self.only:
                continue
            write_midi(mid / f"{t['id']}.mid", t["notes"], bpm)
            md.append(f"## {t['id']} ({t['kind']})")
            md.append(f"- Setup: {t.get('reference_setup', '')}")
            md.append(f"- MIDI: `midi/{t['id']}.mid`")
            if "sweep" in t:
                sw = t["sweep"]
                names = ", ".join(sw["ref"].format(v=v) for v in sw["values"])
                md.append(f"- Knob values v: {', '.join(map(str, sw['values']))}")
                md.append(f"- Files: {names}")
            else:
                md.append(f"- File: {t['ref']}")
            md.append("")
        (self.out_dir / "RENDER_GUIDE.md").write_text("\n".join(md))
        print(f"wrote {self.out_dir / 'RENDER_GUIDE.md'} and {len(list(mid.glob('*.mid')))} MIDI files in {mid}")
        return 0


def write_midi(path, notes, bpm, ppq=480):
    """Type-0 SMF with the same note timing tinyv_render uses."""
    tps = ppq * bpm / 60.0
    vel = int(notes.get("vel", 100))
    ev = []
    if "seq" in notes:
        for item in notes["seq"].split(","):
            n, rest = item.split("@")
            st, du = rest.split(":")
            ev.append((float(st), float(du), note_number(n)))
    else:
        spec = notes.get("chord", notes.get("note", "C4"))
        for n in str(spec).split(","):
            ev.append((0.0, float(notes.get("hold", 1.0)), note_number(n)))
    msgs = []
    for st, du, n in ev:
        msgs.append((round(st * tps), 1, bytes([0x90, n, vel])))
        msgs.append((round((st + du) * tps), 0, bytes([0x80, n, 0])))
    msgs.sort(key=lambda m: (m[0], m[1]))

    def vlq(v):
        out = [v & 0x7F]
        v >>= 7
        while v:
            out.insert(0, (v & 0x7F) | 0x80)
            v >>= 7
        return bytes(out)

    us = int(round(60_000_000 / bpm))
    trk = bytearray(b"\x00\xff\x51\x03" + us.to_bytes(3, "big"))
    last = 0
    for tick, _, m in msgs:
        trk += vlq(tick - last) + m
        last = tick
    tail_ticks = round(float(notes.get("tail", 0.5)) * tps)
    trk += vlq(tail_ticks) + b"\xff\x2f\x00"
    data = b"MThd" + (6).to_bytes(4, "big") + (0).to_bytes(2, "big") + (1).to_bytes(2, "big") + ppq.to_bytes(2, "big")
    data += b"MTrk" + len(trk).to_bytes(4, "big") + bytes(trk)
    Path(path).write_bytes(data)


# ----------------------------------------------------------------------------------------------------------------------
# self-test: synthetic references from TinyV with a hidden knob map, then check that `fit` recovers it
SELFTEST = {   # test id -> knob values used (subset keeps it quick)
    "filter_cutoff_24": [16, 64, 112],
    "filter_reso": [32, 96],
    "drive": [32, 96],
    "env_attack": [48, 96],
    "env_decay": [24, 96],
    "env_release": [24, 96],
    "unison_detune": [32, 112],
    "unison_width": [64, 127],
    "chorus_rate": [48, 112],
    "chorus_depth": [48, 112],
    "phaser_rate": [48, 112],
    "delay_feedback": [48, 112],
    "delay_damp": [48, 127],
    "reverb_size": [32, 112],
    "reverb_damp": [32, 127],
}


def hidden_map(test, v):
    lo, hi = test["sweep"].get("range", [0.0, 1.0])
    return lo + (hi - lo) * (0.08 + 0.84 * (v / 127.0) ** 1.35)


def selftest(args):
    out = Path(args.out_dir) / "selftest"
    ref = out / "ref"
    ref.mkdir(parents=True, exist_ok=True)
    manifest = json.loads(Path(args.manifest).read_text())
    by_id = {t["id"]: t for t in manifest["tests"]}
    only = set(args.only.split(",")) if args.only else None
    chosen = {k: v for k, v in SELFTEST.items() if only is None or k in only}
    for k, vals in chosen.items():             # restrict sweeps to the self-test subset
        by_id[k]["sweep"]["values"] = vals
    r = Renderer(find_renderer(args.renderer), manifest, out)
    jobs = []
    for t in manifest["tests"]:                # 24-bit "references" exercise the integer WAV path
        if "sweep" in t and t["id"] in chosen:
            for v in t["sweep"]["values"]:
                jobs.append((t, {t["sweep"]["param"]: hidden_map(t, v)}, ref / t["sweep"]["ref"].format(v=v)))
        elif "ref" in t and (t["kind"] == "spectrum" or t.get("role") == "norm"):
            jobs.append((t, {}, ref / t["ref"]))
    tri = by_id["osc_tri_c2"]                 # negative control: a triangle posing as the saw reference
    neg = out / "negative_saw_c2.wav"
    jobs.append((tri, {}, neg))
    t0 = time.time()
    with cf.ThreadPoolExecutor(max_workers=args.jobs) as ex:
        list(ex.map(lambda j: r.render(j[0], j[1], dest=j[2], bits=24), jobs))
    print(f"selftest: rendered {len(jobs)} synthetic references in {time.time() - t0:.1f} s")

    tmp_manifest = out / "tests.json"
    tmp_manifest.write_text(json.dumps(manifest))
    sub = argparse.Namespace(**vars(args))
    sub.manifest = str(tmp_manifest)
    sub.ref_dir = str(ref)
    sub.out_dir = str(out)
    sub.only = ",".join(list(chosen) + [t["id"] for t in manifest["tests"] if t["kind"] == "spectrum"])
    cal = Calibrator(sub)
    failures = 0

    # 1. spectra: identical source -> ~0 dB distance; triangle vs saw -> large distance
    for t in manifest["tests"]:
        if t["kind"] != "spectrum":
            continue
        row = cal.compare(t, ref / t["ref"], {}, t["id"])
        ok = row["lsd_db"] < 0.5 and all(abs(d) < 0.25 for d in row["delta"].values() if np.isfinite(d))
        failures += not ok
        print(f"  {'ok ' if ok else 'FAIL'} {t['id']:16s} lsd {row['lsd_db']:.3f} dB  tilt {row['ref']['tilt_db_per_oct']:+.2f} dB/oct")
    row = cal.compare(by_id["osc_saw_c2"], neg, {}, "negative")
    ok = row["lsd_db"] > 3.0
    failures += not ok
    print(f"  {'ok ' if ok else 'FAIL'} negative control (tri vs saw): lsd {row['lsd_db']:.2f} dB (must be > 3)")

    # 2. sweeps: fit must recover the hidden map (or match the feature where the parameter is not identifiable)
    results = cal.fit()
    print("\nselftest recovery:")
    for tid, res in results.items():
        t = by_id[tid]
        for p in res["points"]:
            truth = hidden_map(t, p["v"])
            dp = abs(p.get("value", float("nan")) - truth)
            err = abs(p["error"]) if p.get("error") is not None else float("inf")
            ok = dp <= 0.03 or err <= 3 * cal.tol(t)
            failures += not ok
            print(f"  {'ok ' if ok else 'FAIL'} {tid:16s} v={p['v']:3d} true {truth:.4f} fit {p.get('value', float('nan')):.4f}"
                  f"  feature err {err:.4f}  ({p['status']})")
    print(f"\nselftest: {'PASSED' if failures == 0 else f'{failures} FAILURE(S)'} "
          f"({r.count + (cal.renderer.count if cal.renderer else 0)} renders, {time.time() - t0:.1f} s)")
    return 1 if failures else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("command", choices=["plan", "measure", "fit", "selftest"])
    ap.add_argument("--manifest", default=str(CAL / "tests.json"))
    ap.add_argument("--ref-dir", default=str(CAL / "ref"))
    ap.add_argument("--out-dir", default=str(CAL / "out"))
    ap.add_argument("--renderer", default=None)
    ap.add_argument("--only", default=None, help="comma-separated test ids")
    ap.add_argument("--grid", type=int, default=9, help="grid points per sweep before refinement")
    ap.add_argument("--iters", type=int, default=6, help="max refinement renders per reference point")
    ap.add_argument("--use-fit", action="store_true", help="measure: use calibration/out/fit.json maps for sweeps")
    ap.add_argument("-j", "--jobs", type=int, default=max(os.cpu_count() or 2, 2))
    args = ap.parse_args()
    if args.command == "selftest":
        return selftest(args)
    cal = Calibrator(args)
    if args.command == "plan":
        return cal.plan()
    if args.command == "measure":
        return cal.measure()
    cal.fit()
    return 0


if __name__ == "__main__":
    sys.exit(main())
