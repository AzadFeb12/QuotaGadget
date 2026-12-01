# QuotaGadget

A Windows desktop widget for live **Codex**, **Claude Code**, and **Antigravity** quota tracking.

<table>
  <tr>
    <td align="center" valign="middle">
      <picture>
        <source media="(prefers-color-scheme: dark)" srcset="docs/screenshots/dark-radial-hover.png">
        <source media="(prefers-color-scheme: light)" srcset="docs/screenshots/light-radial-hover.png">
        <img alt="Normal mode with floating hover toolbar" src="docs/screenshots/dark-radial-hover.png" width="160">
      </picture>
      <br><sub><b>Normal</b></sub>
    </td>
    <td align="center" valign="middle">
      <picture>
        <source media="(prefers-color-scheme: dark)" srcset="docs/screenshots/dark-compact.png">
        <source media="(prefers-color-scheme: light)" srcset="docs/screenshots/light-compact.png">
        <img alt="Compact mode" src="docs/screenshots/dark-compact.png" width="215">
      </picture>
      <br><sub><b>Compact</b></sub>
      <br><br>
      <picture>
        <source media="(prefers-color-scheme: dark)" srcset="docs/screenshots/dark-menu.png">
        <source media="(prefers-color-scheme: light)" srcset="docs/screenshots/light-menu.png">
        <img alt="Tray and widget context menu" src="docs/screenshots/dark-menu.png" width="170">
      </picture>
      <br><sub><b>Tray &amp; Context Menu</b></sub>
    </td>
    <td align="center" valign="middle">
      <picture>
        <source media="(prefers-color-scheme: dark)" srcset="docs/screenshots/dark-settings.png">
        <source media="(prefers-color-scheme: light)" srcset="docs/screenshots/light-settings.png">
        <img alt="Settings" src="docs/screenshots/dark-settings.png" width="220">
      </picture>
      <br><sub><b>Settings</b></sub>
    </td>
  </tr>
</table>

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
