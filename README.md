# QuotaGadget

QuotaGadget v1.0 displays remaining usage and reset countdowns on the Windows desktop. Both editions are standalone x64 executables built with C++20 and Direct2D. They refresh on launch and every five minutes, support dark and light Windows 11 Acrylic, and follow the taskbar theme for the tray icon. They require no additional runtime.

## Full edition · QuotaGadget.exe

The expanded card shows Codex, Claude Code, and Antigravity accounts together. Click the circular arrow for an immediate refresh, including the current Antigravity tier. Hover over a meter for its local reset time, a name for the full account label, or the saved-reset count for expiry dates. Drag an account header to reorder the cards. The chevron switches between the card and the compact pill.

The gear opens Settings in the same window. Add a provider to import its available default login or start a browser sign-in. Additional Codex and Claude accounts have their own CLI profile. Removing a row clears its cached quota and keeps the profile on disk. Settings also controls the theme, window stacking, and Windows startup. The tray icon shows or hides the gadget on click and offers Refresh and Quit on right-click.

## Minimal edition · QuotaGadget-Minimal.exe

Minimal detects the default Codex sign-in and the running Antigravity desktop app. A ring around each provider icon shows its remaining quota. The upper arc shows the five-hour window and the lower arc shows the week. A single window gets one continuous arc. Antigravity displays Gemini quotas only. When neither provider is available, the card displays “Waiting for desktop apps…”.

Drag anywhere to move the card, double-click to refresh, or click the tray icon to hide or show it. Right-click the tray icon and choose **Exit** to quit. Minimal shares window placement, Always on Top, and the theme preference with Full. Its desktop mode reads the existing Codex login and queries the local Antigravity daemon without launching a CLI, renewing credentials, or keeping a quota cache.

## Data and providers

Both editions use `%APPDATA%\QuotaGadget\accounts.json` for settings. The Auto theme follows the Windows app theme. Full keeps cached quotas alongside this file and additional CLI profiles under the `profiles` subdirectory. Imported default profiles are read-only. Codex and Claude need a valid provider sign-in for online quota requests. Full can also use local Claude Desktop usage history. For Antigravity, Full checks the running daemon first, then tries the installed `agy` CLI.

## Build and test

Use a Windows x64 Visual Studio Native Tools shell with MSVC and the Windows SDK, or the staged portable toolchain in this checkout.

~~~powershell
powershell -ExecutionPolicy Bypass -File build\build-cpp.ps1 -RenderPreviews obj\v1-previews
~~~

The script runs the native tests and writes both executables to `dist-v1`. The preview option renders seven Full PNGs and three Minimal PNGs at 192 DPI using synthetic data. Omit the option for a regular build.

To inspect either edition with synthetic data, point it at a separate settings file outside the normal application data folder. Isolated mode displays the sibling `cache.json`, skips live provider requests and sign-in, and saves preferences locally. The optional tray flag suppresses the notification icon.

~~~powershell
.\dist-v1\QuotaGadget.exe --isolated --config .\obj\sample\accounts.json --no-tray
.\dist-v1\QuotaGadget-Minimal.exe --isolated --config .\obj\sample\accounts.json --no-tray
~~~

QuotaGadget uses unofficial provider endpoints. Product names and logos belong to their respective owners.

[MIT License](LICENSE)
