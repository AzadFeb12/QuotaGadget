# QuotaGadget

QuotaGadget v1.0 displays remaining quota for Codex, Claude Code, and Antigravity accounts on the Windows desktop. The standalone x64 executable uses C++20, Direct2D, and DirectComposition. It refreshes on launch and every five minutes.

## Radial modes and controls

- **Normal** stacks provider rings with 5-hour and weekly percentages and reset countdowns. Hover to reveal **Refresh**, **Compact**, and **Settings**.
- **Compact** shows a horizontal row of micro-rings and each account’s weekly percentage when available. Click the down chevron to expand. If the accounts exceed the available width, scroll to see the rest.

Double-click either mode to switch. Hover over a Normal account row or Compact micro-ring for its identity, provider, tier, remaining percentages, countdowns, and local reset times. The tooltip also shows saved Codex resets and marks stale quota.

Right-click the widget for **Refresh**, **Compact mode**, **Settings**, **Hide**, and **Quit**. The menu checks **Compact mode** when it is active.

Drag the surface to move the gadget. To reorder accounts, open **Settings** and drag an account by its grip. Release to save the order or press Esc to cancel. Click the tray icon to show or hide the gadget. Right-click it for visibility, refresh, Settings, and Quit.

## Accounts and preferences

In Settings, add a provider to import its available default login or start a browser sign-in. Imported default profiles are read-only. Additional Codex and Claude accounts have their own CLI profiles. For an owned Codex profile, the gadget can read quota from the local Codex CLI when the direct usage request yields no usable data. Removing an account clears its cached quota and keeps the profile on disk. Claude can use local Claude Desktop usage history. For Antigravity, the gadget checks the running daemon first, then tries the installed `agy` CLI.

Settings also controls Always on top, Start with Windows, and the Auto, Dark, and Light themes. Auto follows the Windows app theme. Preferences and account order are stored in `%APPDATA%\QuotaGadget\accounts.json`, cached quotas in the adjacent `cache.json`, and additional CLI profiles under `profiles`. The saved `collapsed` preference restores Compact mode.

## Build and test

Use a Windows x64 Visual Studio Native Tools shell with MSVC and the Windows SDK, or the staged portable toolchain in this checkout.

~~~powershell
powershell -ExecutionPolicy Bypass -File build\build-cpp.ps1 -RenderPreviews obj\v1-previews
~~~

The script runs the native tests and writes `dist\QuotaGadget.exe`. It uses the Windows inbox Universal CRT and a checksum-pinned UPX build step. The verified x64 build is 193 KiB against a 300 KiB limit. Pass `-OutDir obj\stage` to build without replacing the current executable.

The preview option renders seven PNGs at 192 DPI with synthetic data. It covers Normal, Compact, and Settings in both themes and includes a tray icon sheet.

To inspect the gadget with synthetic data, point it at a separate settings file outside the normal application data folder. Isolated mode displays the sibling `cache.json`, skips live provider requests and sign-in, and saves preferences locally. The optional tray flag suppresses the notification icon.

~~~powershell
.\dist\QuotaGadget.exe --isolated --config .\obj\sample\accounts.json --no-tray
~~~

## Source layout

The four layers live in `src/core`, `src/platform`, `src/providers`, and `src/ui`. The Windows entry point is in `src/app`, with the manifest and images in `resources`. See [ARCHITECTURE.md](ARCHITECTURE.md) for dependency, rendering, and worker details.

QuotaGadget uses unofficial provider endpoints. Product names and logos belong to their respective owners.

[MIT License](LICENSE)
