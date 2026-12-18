# Resident Evil 4 (Zeebo / BREW) — Symbian S60v3 & Nokia E6 Port

A native ARM port of **Resident Evil 4 Mobile (Zeebo Edition / BREW)** for **Symbian S60 3rd Edition (`320×240`)** and **Nokia E6 (`640×480` VGA)** devices.

Instead of emulating a CPU, this project loads and executes the original ARM BREW module (`bio4_brew.mod`) natively on Symbian's ARM11 processor through a custom BREW compatibility runtime, paired with a dual-path software OpenGL ES 1.1 renderer (VFP2 & zero-float integer), an IMA-ADPCM WAV + MIDI audio engine, an English translation patcher, and a built-in launcher.

**Port by Dafidz ID**

---

## Key Features

- **Native ARM BREW Execution (`port/brew_rt.c`)**
  - Implements the BREW ABI, `IShell`, `IFileMgr`, `IFile`, `IHeap`, `IDisplay`, `IHID`/`IHIDDevice`, `IEGL11`, `IGL11`, and `IMedia` interfaces natively with zero Open C / libc dependencies.
  - Clean in-game exit handling (`IShell::CloseApplet`) and safe suspend/resume support.
- **Dual Software OpenGL ES 1.1 Renderer (`port/gl.c`)**
  - **VFP2 hardware float path (`gl_vfp.o`)** — automatically selected on VFP2-capable phones (Nokia E72, E6, N95, N82, etc.).
  - **Zero soft-float ARM11 integer path (`gl_soft.o`)** — 100% pure integer fixed-point pipeline (zero `__aeabi_f*` calls) with a 256-entry 1-iteration Newton reciprocal LUT, tailored for non-VFP 369 MHz phones (Nokia E63, E71, etc.).
  - **3-Mode Light Mode**:
    - `OFF` — Full `320×240` 3D rendering.
    - `HALF` — `320×120` 3D rendering with full `320×240` 2D HUD & menus.
    - `ULTRA` — `160×120` 3D rendering (4× fewer 3D pixels & 38 KB Z-buffer) with razor-sharp `320×240` HUD, subtitles, and menus (auto-enabled by default on non-VFP devices).
  - Supports Qualcomm ATC (`0x8C92` / `0x8C93` / `0x87EE`) textures with automatic opaque-alpha stripping and mipmap generation.
- **Audio Engine (`port/snd.c`, `symbian/src/main.cpp`)**
  - 22050 Hz stereo software mixer (`CMdaAudioOutputStream`) for IMA-ADPCM & PCM WAV sound effects.
  - Background music playback via Symbian `CMidiClientUtility`, with an ON/OFF toggle in the launcher.
- **Built-in Launcher (`symbian/src/main.cpp`)**
  - **Custom Key Mapping** — remap every game action to any phone key.
  - **Light Mode (`OFF` / `HALF` / `ULTRA`)** & **Adaptive Frame Skip** to prevent slow motion on 369 MHz CPUs.
  - **FPS Meter** overlay toggle.
  - **Music (BGM)** toggle.
  - **Cheat Menu** — `Infinite Ammo` and `Max Pesetas`.
- **Full English Translation Patcher (`translate_en.py`, `en_strings.json`)**
  - Translates Portuguese game strings (`common.h2z`, `3d_base.h2z`, `bio4_brew.mod`) into English during packaging.
- **PC Unicorn Emulator Test Harness (`emu/`)**
  - Runs `bio4_brew.mod` on Linux via Unicorn Engine to verify rendering, controls, and gameplay frames before building for Symbian.

---

## Supported Devices

| Target | Installer | Resolution | Renderer |
|---|---|---|---|
| Nokia E72, N95, N82, N86, E5, etc. | `RE4_Zeebo_S60v3.sisx` | `320×240` | VFP2 (`gl_vfp.o`) |
| Nokia E63, E71, E66, E51, etc. (369 MHz, no VFP) | `RE4_Zeebo_S60v3.sisx` | `320×240` (`ULTRA` 3D `160×120`) | Pure Integer (`gl_soft.o`) |
| Nokia E6-00 (Symbian Anna / Belle) | `RE4_Zeebo_E6_640x480.sisx` | `640×480` VGA fullscreen | VFP2 (`gl_vfp.o`) |

---

## Repository Structure

```text
.
├── port/               # Native BREW runtime, software GL ES 1.1, WAV/MIDI audio bridge
│   ├── brew_rt.c
│   ├── gl.c
│   ├── rt.h
│   └── snd.c
├── symbian/            # Symbian S60v3/E6 app, DirectScreenAccess, launcher UI, build files
│   ├── data/           # Resource files (.rss) & app icons
│   ├── group/          # bld.inf & re4z.mmp
│   ├── inc/
│   ├── sis/            # Package definitions (re4z.pkg, re4z_e6.pkg)
│   └── src/main.cpp
├── emu/                # Linux PC Unicorn ARM emulator & GL test harness
├── build_symbian.sh    # Build & sign S60v3 (320×240) installer
├── build_e6.sh         # Build & sign Nokia E6 (640×480) installer
├── clangobj.sh         # Clang ARM11 object compiler helper
├── make_data.sh        # Prepare & patch game data for packaging
├── translate_en.py     # Portuguese -> English text patcher
├── en_strings.json     # English translation table
└── LICENSE             # GNU General Public License v3.0
```

---

## Building from Source

### Prerequisites
- Symbian S60 3rd Edition FP2 SDK + GCCE toolchain (`arm-none-symbianelf-*`, `bldmake`, `abld`, `makesis`, `signsis`).
- Android NDK Clang (used by `clangobj.sh` for ARM11 `-O3` compilation of `port/gl.c` and `port/snd.c`).
- Python 3 (for `translate_en.py` and ELF relocation fixup).
- Your own legally obtained Resident Evil 4 Zeebo BREW data placed in `raw/`.

### Build Commands
```bash
# Build S60v3 universal (320x240, VFP2 + non-VFP)
./build_symbian.sh

# Build Nokia E6 VGA fullscreen (640x480)
./build_e6.sh
```

Signed `.sisx` packages are output to `dist/`.

---

## Disclaimer

This repository contains **source code only**. Original proprietary game assets (`bio4_brew.mod`, `*.h2z`, audio, textures, and prebuilt `.sisx` packages) are **not** included. *Resident Evil 4* is a trademark of Capcom Co., Ltd.

---

## License

This project is licensed under the **GNU General Public License v3.0 (GPL-3.0)** — see the [LICENSE](LICENSE) file for full details.
