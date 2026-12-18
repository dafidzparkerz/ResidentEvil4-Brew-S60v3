# Resident Evil 4 (Zeebo / BREW) — Symbian S60v3 & Nokia E6 Port

Native ARM Symbian S60v3 (`320×240`) and Nokia E6 (`640×480` VGA) port of **Resident Evil 4 Mobile (Zeebo Edition / BREW)**, running the original ARM BREW module natively on Symbian with a custom software OpenGL ES 1.1 renderer, IMA-ADPCM WAV + MIDI audio engine, English translation patcher, and built-in launcher.

**Port by Dafidz ID**

## Features
- **Native ARM BREW runtime** (`port/brew_rt.c`) — runs `bio4_brew.mod` directly on ARM11 without CPU emulation.
- **Dual Software OpenGL ES 1.1 Renderer** (`port/gl.c`):
  - **VFP2 path** (`gl_vfp.o`) for Nokia E72, E6, N95, N82, etc.
  - **Zero soft-float ARM11 integer path** (`gl_soft.o`) for non-VFP devices like Nokia E63 & E71 (`369 MHz`).
  - **3-mode Light Mode**: `OFF` (`320×240`), `HALF` (`320×120`), and `ULTRA` (`160×120` 3D with crisp `320×240` HUD & menus).
- **Audio** (`port/snd.c` + `symbian/src/main.cpp`): 22050 Hz IMA-ADPCM WAV SFX software mixer + Symbian `CMidiClientUtility` BGM (with Music ON/OFF toggle).
- **Built-in Launcher**: Custom Key Mapping, Light Mode (`OFF` / `HALF` / `ULTRA`), FPS Meter, Adaptive Frame Skip, Music toggle, and Cheat Menu (`Infinite Ammo`, `Max Pesetas`).
- **English Translation Patcher** (`translate_en.py`, `en_strings.json`).
- **PC Unicorn Emulator Harness** (`emu/`) for testing and verifying rendering & gameplay on Linux.

## Repository Structure
- `port/` — BREW runtime (`brew_rt.c`), software GL ES 1.1 (`gl.c`), WAV/MIDI audio bridge (`snd.c`), headers (`rt.h`).
- `symbian/` — Symbian S60v3 / E6 application, DirectScreenAccess display, launcher UI, and `.mmp`/`.rss`/`.pkg` build files.
- `emu/` — PC Unicorn ARM emulator & software GL test harness.
- `build_symbian.sh` / `build_e6.sh` — Build & sign S60v3 (`320×240`) and Nokia E6 (`640×480`) `.sisx` installers.
- `translate_en.py` / `en_strings.json` — Portuguese-to-English text patcher for game data.

> **Note:** Original proprietary game assets (`raw/`, `*.h2z`, `bio4_brew.mod`, `.sisx` installers) are **not** included in this repository. Provide your own legally obtained copy of the game data to build.
