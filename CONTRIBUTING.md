# Contributing to TinyV

Thanks for your interest. Please read this before opening a pull request.

## Licensing of contributions
TinyV is released under the GNU General Public License v3.0 only (`GPL-3.0-only`, see [LICENSE](LICENSE)).
The author, Mathew Taylor, holds the copyright to all of it, so they can also release builds under other terms,
for example a free desktop VST3/CLAP plug-in under its own licence.

So that contributed code can be released the same way, **every pull request needs an explicit contributor agreement**.
Add this sentence to the pull request description:

> I am the author of this contribution (or have the right to submit it). I license it to the project under
> GPL-3.0-only, and I grant Mathew Taylor a perpetual, worldwide, non-exclusive, royalty-free, irrevocable licence to use,
> modify, sublicense and distribute it under any other licence, including proprietary or freeware terms.

Pull requests without that statement can't be merged.

## Code rules
- `dsp/` and `presets/` must be original C++17 that you wrote yourself. Don't copy, include or link third-party code
  there, GPL or otherwise. Keep both folders free of host, OS and framework headers. `scripts/test.sh` enforces part of this.
- **Clean room:** no disassembly, decompilation or inspection of third-party synth binaries, and no extracted tables,
  samples, factory preset dumps, logos or panel graphics. Sound matching is done only by black-box comparison of audio
  renders (see `calibration/`).
- Never commit reference audio or third-party patch files. `.gitignore` already excludes `calibration/ref/`,
  `banks/`, `*.syx`, `*.fxb` and `*.fxp`.
- `scripts/test.sh` must pass before you submit.
