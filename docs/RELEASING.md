# Releasing and repository layout

TinyV lives in two repositories.

| Repository | Visibility | Contents |
|---|---|---|
| `TinyV` (this one) | public, GPL-3.0-only | `dsp/` engine, `presets/`, the Move/Schwung module (`move/`), tests, tools, calibration scripts |
| `TinyV-plugin` | private | the closed VST3 / CLAP wrapper, its GUI, installer and licensing. It includes this repository as a git submodule and builds `dsp/` and `presets/` from it |

## Why two repositories
The author holds the copyright to all of `dsp/` and `presets/`, so those files can be published under GPL-3.0-only here and
also used in a closed-source plug-in. Wrapper code lives only in the private repository, so nothing forces it open.

## Rules
- **Fix the engine here first.** A change to `dsp/` or `presets/` is made in this repository, then the private repository
  updates its submodule pointer. Never edit the engine inside the submodule checkout.
- **Contributor agreement.** An outside contribution can only go into the closed build if its author agreed to the
  relicensing sentence in [CONTRIBUTING.md](../CONTRIBUTING.md). Do not merge a pull request without it.
- **Nothing third-party.** No reference audio, factory preset dumps, bank files, logos or panel art, in either repository.
  `.gitignore` already excludes `calibration/ref/`, `banks/`, `*.syx`, `*.fxb`, `*.fxp`.
- **Framework licences.** JUCE is GPL or commercial: a closed JUCE build needs a commercial JUCE licence. The VST3 SDK
  (3.8 and later) and CLAP are MIT and need nothing.
- **Commit identity.** Use the GitHub no-reply address, not a personal email.

## Cutting a Move release
1. `bash scripts/test.sh` must pass.
2. `bash scripts/build.sh` writes `TinyV.tar.gz`.
3. Tag the commit (`git tag v0.1.0`), push the tag, and attach `TinyV.tar.gz` to a GitHub release.
