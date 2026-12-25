# Crimson Shift

Static Xbox 360 PowerPC recompilation of **Forza Motorsport 4** (USA + Title Update v4, Title ID `4D530910`) built on **ShiftGlue SDK** (`shift-native-unified`) and the shared **Shift Engine** Native ForzaTech Vulkan 1.3 renderer and FMOD audio backend.

## Legal & Clean-Room Notice

This repository contains **zero retail game assets, executables, disassembly, or decompiled code**. Users must supply their own legally dumped Xbox 360 *Forza Motorsport 4* Disc 1 (Play Disc), Disc 2 (Content Install Disc), Title Update v4 (`tu00000008_00000000`), and optional Marketplace DLC STFS packages.

## Day-0 Architecture

- **SDK:** `thirdparty/shiftglue-sdk` pinned to `shift-native-unified` (`e28abdc2e1efb71228f947b9039cc6af881b6be9`).
- **Native Renderer / Audio:** Sibling `../shift-engine` (`shift_forzatech_render.dll` ABI v25+, `shift_forzatech_audio.dll` ABI v7+, `SHIFT_TITLE_FM4`).
- **Targets:** Desktop Windows/Linux/macOS (4K Retail Pure >= 144 fps) and Android `arm64-v8a` (Odin 2 Portal 1080p SGSR2 75% locked 60 fps).
- **Verification:** 5-Layer Paired Parity Bundles + `NC1–NC6` negative controls + host unit tests (`ctest`).

## Quick Start (Once Disc 1 & Disc 2 ISOs Are Placed on `E:\roms\xbox360`)

```powershell
python tools/crimson_setup.py --disc1 "E:\roms\xbox360\Forza Motorsport 4 (Disc 1).iso" `
                              --disc2 "E:\roms\xbox360\Forza Motorsport 4 (Disc 2).iso" `
                              --tu "E:\roms\xbox360\Forza Motorsport 4 (USA) (v4)\tu00000008_00000000" `
                              --dlc-dir "E:\roms\xbox360"
.\tools\prepare-rexglue.ps1
.\tools\build.ps1 -Step all
```
