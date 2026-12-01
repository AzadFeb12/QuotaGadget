# QuotaGadget

A Windows desktop widget and macOS menu-bar popover for live **Codex**, **Claude Code**, and **Antigravity** quota tracking.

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

**Windows (PowerShell):**

```powershell
irm https://raw.githubusercontent.com/TomGuo15/QuotaGadget/main/install.ps1 | iex
```

**macOS 13+ (Terminal):**

```sh
curl -fsSL https://raw.githubusercontent.com/TomGuo15/QuotaGadget/main/install.sh | sh
```

Re-run the same command to upgrade in place. The installers verify the downloaded package against `SHA256SUMS.txt` before replacing it. You can also download `QuotaGadget.exe` or `QuotaGadget.dmg` directly from [Releases](https://github.com/TomGuo15/QuotaGadget/releases/latest). On macOS, open the disk image and drag `QuotaGadget.app` into Applications. The ad-hoc signed Universal app supports Intel and Apple silicon.

Existing local logins are detected automatically; add or reorder accounts anytime in **Settings**.

On macOS, click the menu-bar gauge to open or close the popover. Right-click or Control-click it for Refresh now, Compact mode, Settings, and Quit. The popover stays open during sign-in. Settings includes Launch at login.

**Windows gestures**

| Action | Gesture |
| --- | --- |
| Switch **Normal ↔ Compact** | Double-click widget, click `⌃` / `⌄`, or right-click → **Compact mode** |
| Inspect reset times & tier | Hover any account row or Compact micro-ring |
| Quick menu | Right-click the widget or the tray icon. Use arrow keys, Home, or End to move, Enter or Space to select, and Esc to dismiss. |
| Move widget / Reorder accounts | Drag widget anywhere · Drag `⋮⋮` rows in **Settings** (`Esc` cancels) |
| Hide / Show | Click the system tray icon |

Data is stored locally in `%APPDATA%\QuotaGadget\` on Windows and `~/Library/Application Support/QuotaGadget/` on macOS (`accounts.json`, `cache.json`, `profiles\`). Imported default CLI logins stay read-only.

## Build & Test

Use a Windows x64 Visual Studio Native Tools shell (MSVC + Windows SDK) or a staged portable toolchain:

```powershell
powershell -ExecutionPolicy Bypass -File build\build-cpp.ps1
```

- Runs all 28 native C++20 unit test groups and outputs `dist\QuotaGadget.exe` (enforcing `< 300 KiB` and `/W4 /WX`).
- Optional flags: `-OutDir obj\stage` (build without replacing `dist\QuotaGadget.exe`), `-RenderPreviews obj\v1-previews` (generate 192 DPI synthetic PNG previews).
- Isolated preview run (no live network/CLI calls): `.\dist\QuotaGadget.exe --isolated --config .\obj\sample\accounts.json --no-tray`. Use your own synthetic `accounts.json` and sibling `cache.json` to preview populated rows.

On macOS with Xcode Command Line Tools installed, run the following from the repository root.

```bash
bash build/build-mac.sh --render-previews obj/mac-previews
```

The script runs native tests, verifies both architectures and the ad-hoc signature, and packages `dist/QuotaGadget.app` and `dist/QuotaGadget.dmg`. Omit the preview option to skip the 2× PNGs.

## Architecture

Strict 4-layer one-way layout (`src/core` ← `src/platform` ← `src/providers` ← `src/ui`, entrypoint in `src/app`, assets in `resources`). See [ARCHITECTURE.md](ARCHITECTURE.md).

---

Uses unofficial provider endpoints; product names and logos belong to their respective owners. [MIT License](LICENSE).
