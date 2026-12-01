# QuotaGadget

Native Windows desktop widget and macOS menu-bar app for live **Codex**, **Claude Code**, and **Antigravity** quota tracking.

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
        <img alt="Context menu" src="docs/screenshots/dark-menu.png" width="170">
      </picture>
      <br><sub><b>Quick Menu</b></sub>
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

## Install

**Windows x64 (PowerShell):**

```powershell
irm https://raw.githubusercontent.com/TomGuo15/QuotaGadget/main/install.ps1 | iex
```

**macOS 13+ Universal (Terminal):**

```sh
curl -fsSL https://raw.githubusercontent.com/TomGuo15/QuotaGadget/main/install.sh | sh
```

Re-run either command anytime to upgrade in place (verified against `SHA256SUMS.txt`), or download [`QuotaGadget.exe`](https://github.com/TomGuo15/QuotaGadget/releases/latest/download/QuotaGadget.exe) and [`QuotaGadget.dmg`](https://github.com/TomGuo15/QuotaGadget/releases/latest/download/QuotaGadget.dmg) directly from [Releases](https://github.com/TomGuo15/QuotaGadget/releases/latest).

## Usage

Existing local CLI and desktop logins are detected automatically on first launch. Add, remove, or reorder multiple accounts anytime in **Settings**.

| Action | Windows (Desktop Widget) | macOS (Menu-Bar Popover) |
| --- | --- | --- |
| **Show / Hide** | Click system tray icon | Click menu-bar gauge |
| **Normal ↔ Compact** | Double-click, click `⌃` / `⌄`, or right-click | Double-click, click `⌃` / `⌄`, or right-click |
| **Inspect reset & tier** | Hover any account row or Compact ring | Hover any account row or Compact ring |
| **Quick menu** | Right-click widget or tray icon | Right-click or `Ctrl`-click menu-bar icon or card |
| **Move / Reorder** | Drag widget anywhere · Drag `⋮⋮` in **Settings** (`Esc` cancels) | Drag `⋮⋮` in **Settings** (`Esc` cancels) |

Configuration, cached quotas, and isolated profiles are stored locally in `%APPDATA%\QuotaGadget\` on Windows and `~/Library/Application Support/QuotaGadget/` on macOS. Imported default logins and Keychain items stay strictly read-only.

## Build from Source

**Windows** — Visual Studio x64 Native Tools (`MSVC` + Windows SDK):

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File build\build-cpp.ps1
```

Runs the native C++20 unit test suite and builds unpacked `dist\QuotaGadget.exe` (`< 300 KiB`, `/W4 /WX`, inbox Windows DLLs only). Optional flags: `-OutDir obj\stage`, `-RenderPreviews obj\previews`.

**macOS 13+** — Xcode Command Line Tools (`clang++` + macOS SDK):

```sh
bash build/build-mac.sh
```

Runs the native C++20 / Objective-C++ test suite (`-Wall -Wextra -Werror`), verifies both `arm64` and `x86_64` slices plus the ad-hoc signature, and packages `dist/QuotaGadget.app` and `dist/QuotaGadget.dmg`. Optional flag: `--render-previews obj/mac-previews`.

To preview synthetic rows offline without live network or CLI calls on either platform, pass `--isolated --config <path/to/accounts.json> --no-tray`.

## Architecture

One-way 4-layer C++20 core (`src/core` ← `src/platform` ← `src/providers` ← `src/ui`, with thin native hosts in `src/app` for Win32/Direct2D and `src/mac` for AppKit/CoreGraphics). See [ARCHITECTURE.md](ARCHITECTURE.md).

---

Uses unofficial provider endpoints; product names and logos belong to their respective owners. [MIT License](LICENSE).
