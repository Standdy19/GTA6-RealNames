# GTA VI Real-World Weapon & Vehicle Names (`real_names.asi`)

[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
[![VISE ABI](https://img.shields.io/badge/VISE%20ABI-v1.7-green.svg)](#requirements)
[![Target Build](https://img.shields.io/badge/Target-Series%20X%201.0.2.1-orange.svg)](#requirements)

**[简体中文说明 (README_CN.md)](README_CN.md)**

A lightweight, open-source **C++20 native VISE plugin (`.asi`)** that appends real-world firearm and vehicle prototype names alongside GTA VI's original lore names — preserving the game's original HUD aesthetic without replacing or breaking immersion.

Example output:
- Weapons: `Klose K17 (Glock 17)`, `Duke 1922 (Colt M1911)`, `Carbine Rifle (Colt M4A1)`
- Vehicles: `Penumbra FF ('97 Mitsubishi Eclipse)`, `Manana ('75 Buick LeSabre)`, `Banshee (Dodge Viper GTS)`

### In-Game Screenshots (Live on GTA VI 1.0.2.1 + VODKA / VISE)

| First-Entry Vehicle HUD | Phone Car-Scanner (Before Entering Locked Car) | Weapon Wheel |
| :---: | :---: | :---: |
| ![Vehicle HUD](screenshots/01_vehicle_hud.jpg) | ![Phone Scanner](screenshots/02_phone_scanner.jpg) | ![Weapon Wheel](screenshots/03_weapon_wheel.jpg) |

---

## Why Native C++ `.asi` Instead of a Luau Script?

Earlier Luau scripts relying on `VISE::_SET_TEXT_LABEL` hit two engine/framework limits:
1. **64-slot global override cap** in `vise_core.dll` — forcing LRU eviction, so unentered street cars and in-game phone vehicle scanner / dealership apps showed no real-world names.
2. **Delayed 1st-entry HUD** — polling/spawn hooks only patched vehicles *after* the HUD banner had already rendered on first entry, requiring you to exit and re-enter a car to see its real name.

**`real_names.asi` v2.0.0 eliminates both completely:**
- **All 59 Weapons + 278 Vehicles active simultaneously in memory** (336 unique localized text entries patched in `< 1 ms` once the text table mounts — zero 64-slot cap, zero LRU eviction).
- **Instant 1st-entry HUD & Phone Scanner App support** — see real-world names the very first time you get into any street car, aim/inspect vehicles in the phone scanner app, browse weapon wheels, or open dealership listings.
- **Zero entity polling, zero runtime overhead** — only a tiny 1.5s pointer check to self-heal if the game reloads a text pack.
- **100% non-destructive & reversible** — original text pointers are preserved in memory and restored cleanly on toggle (`Ctrl+F11`) or game exit. Never modifies game files on disk.
- **Zero external dependencies** — statically linked x64 PE DLL importing only Windows system DLLs (`KERNEL32.dll`, `msvcrt.dll`, `USER32.dll`).
- **Dual Editions**:
  - `GTA6-RealNames-v2.0.0-EN.zip` — Native English real-world names (pure ASCII).
  - `GTA6-RealNames-v2.0.0-ZH.zip` — Simplified Chinese real-world names (`克洛泽 K17 (格洛克 17)` / `女妖 (道奇蝰蛇 Viper)`).

---

## Requirements

- **Game Build**: GTA VI Console Build `1.0.2.1`
- **Mod Runtime**: **VODKA Launcher** (v0.7.0+ / v0.9.2+) or any loader with **VISE Core** (`vise_core.dll` ABI v1.7+)
- **OS**: Windows 10 / 11 (x64)

> **Note:** This plugin does **not** require `vise-luau.asi`. If you used an older `real_names.luau` script, disable or remove it from `scripts\` to avoid duplicate parentheses.

---

## Installation

### Method 1: VODKA Launcher (Recommended)
1. Download either `GTA6-RealNames-v2.0.0-EN.zip` (English) or `GTA6-RealNames-v2.0.0-ZH.zip` (Chinese) from [Releases](../../releases/latest).
2. Extract `plugins/real_names.asi` into your VODKA installation's `plugins\` folder (so you have `<VODKA_DIR>\plugins\real_names.asi`).
3. Open **VODKA Launcher → Mods → VISE → Plugins** and ensure `real_names.asi` is toggled **ON**.
4. *(Optional)* In VODKA Launcher's **Mods** tab, link this GitHub repository (`Standdy19/GTA6-RealNames`) to enable one-click update checks.

### Method 2: Manual / Other VISE Loaders
Drop `real_names.asi` into your VISE `plugins\` directory. Remove the file at any time to uninstall cleanly.

---

## In-Game Hotkeys

Hotkeys only trigger while the game window is focused:

| Hotkey | Action |
| :--- | :--- |
| **`Ctrl + F11`** | Toggle all real-world name annotations **ON / OFF** (instantly restores original names) |
| **`Ctrl + Shift + F11`** | Toggle optional **82 manufacturer / brand dual-tags** **ON / OFF** (default **OFF** to prevent redundant brand names like `Declasse (Chevrolet) — Granger ('15 Chevrolet Suburban)`) |

---

## Coverage Summary

- **59 Firearms & Throwables** (Pistols, Revolvers, SMGs, Shotguns, Assault Rifles, DMRs, Snipers, LMGs, Heavy/Special, Throwables)
- **278 Vehicles** (Cars, SUVs, Pickups, Motorcycles, Boats, Aircraft, Commercial, Emergency & Military — carefully audited against real-world counterparts, with shared-label variant collision protection)
- **82 Optional Vehicle Manufacturers** (toggleable via `Ctrl+Shift+F11`)

---

## Building from Source & Running Offline Verification

Requires **MinGW-w64 x86_64 `g++`** (C++20) on `PATH`:

```powershell
# Build both EN and ZH editions + run all 7 offline end-to-end verification tests on each
.\build.ps1

# Or build a single edition
.\build.ps1 -Edition EN
.\build.ps1 -Edition ZH
```

The included offline test harness (`tests/test_real_names.cpp`) loads the real compiled `real_names.asi` against a synthetic GTA VI `1.0.2.1` memory image with all 7 AOB/prologue checks and a mock RAGE text table, verifying ABI v1.7 compliance, full 336-label simultaneous patching, UTF-8 safe byte truncation (`<= 250 B`), keep-alive reload healing, and 100% clean pointer restoration on shutdown.

---

## Disclaimer & License

- Released under the [MIT License](LICENSE) by **Standdy19**.
- Contains **zero** copyrighted Rockstar Games assets, executables, or third-party VISE binaries — only original open-source C++20 code and curated real-world reference mappings.
- Intended strictly for single-player / offline experimentation.
