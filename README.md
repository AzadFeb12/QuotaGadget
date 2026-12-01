# QuotaGadget

A **299 KiB** native Windows desktop widget for live **Codex**, **Claude Code**, and **Antigravity** quota tracking. Written in pure C++20 with Direct2D and DirectComposition — zero .NET runtime, zero VC++ Redistributable, zero external DLLs.

## Highlights

- **Tiny & self-contained:** Single unpacked x64 `QuotaGadget.exe` (`299 KiB`), ~10 MiB RAM, Windows 10/11 OS-inbox DLLs only.
- **2-mode Radial UI:** Frameless zero-outline glass in **Normal** (vertical `5h` → `Wk` rings & countdowns) and **Compact** (horizontal micro-rings capsule), with **Auto / Dark / Light** themes.
- **Multi-account & auto-import:** Auto-imports existing Codex, Claude, and Antigravity logins on first launch; supports multiple isolated Codex/Claude profiles and live Antigravity daemon / `agy` CLI detection.
- **Background CLI auto-updates:** Quietly updates Codex, Claude, and `agy` every 12h (with a 1h retry if a CLI is actively in use) — toggleable or triggered manually in Settings.

## Quick Start

1. Download **`QuotaGadget.exe`** from [Releases](https://github.com/TomGuo15/QuotaGadget/releases/latest) and run it (no installer required).
2. Existing local logins are detected automatically; add or reorder accounts anytime in **Settings**.

| Action | Gesture |
| --- | --- |
| Switch **Normal ↔ Compact** | Double-click widget, click `⌃` / `⌄`, or right-click → **Compact mode** |
| Inspect reset times & tier | Hover any account row or Compact micro-ring |
| Quick menu | Right-click the widget or the tray icon. Use arrow keys, Home, or End to move, Enter or Space to select, and Esc to dismiss. |
| Move widget / Reorder accounts | Drag widget anywhere · Drag `⋮⋮` rows in **Settings** (`Esc` cancels) |
| Hide / Show | Click the system tray icon |

Data is stored locally in `%APPDATA%\QuotaGadget\` (`accounts.json`, `cache.json`, `profiles\`). Imported default CLI logins stay read-only.

## Build & Test

Use a Windows x64 Visual Studio Native Tools shell (MSVC + Windows SDK) or a staged portable toolchain:

```powershell
powershell -ExecutionPolicy Bypass -File build\build-cpp.ps1
```

- Runs all 28 native C++20 unit test groups and outputs `dist\QuotaGadget.exe` (enforcing `< 300 KiB` and `/W4 /WX`).
- Optional flags: `-OutDir obj\stage` (build without replacing `dist\QuotaGadget.exe`), `-RenderPreviews obj\v1-previews` (generate 192 DPI synthetic PNG previews).
- Isolated preview run (no live network/CLI calls): `.\dist\QuotaGadget.exe --isolated --config .\obj\sample\accounts.json --no-tray`. Use your own synthetic `accounts.json` and sibling `cache.json` to preview populated rows.

## Architecture

Strict 4-layer one-way layout (`src/core` ← `src/platform` ← `src/providers` ← `src/ui`, entrypoint in `src/app`, assets in `resources`). See [ARCHITECTURE.md](ARCHITECTURE.md).

---

Uses unofficial provider endpoints; product names and logos belong to their respective owners. [MIT License](LICENSE).
