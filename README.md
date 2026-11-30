# QuotaGadget

QuotaGadget v1.0 displays remaining Codex, Claude Code, and Antigravity usage on the Windows desktop. One standalone x64 executable contains three skins, built with C++20, Direct2D, and DirectComposition. It refreshes on launch and every five minutes.

## Skins and controls

Choose a skin in **Settings → Skin**. All three use the same accounts and display order.

- **Card** shows quota meters, reset countdowns, and subscription details. Hover over a meter for the local reset time or the saved-reset count for expiry dates. The chevron collapses the card.
- **Radial** shows remaining quota as arcs around each provider icon. Hover for account details, reset times, and the corner refresh and Settings controls. Double-click the surface for an immediate refresh.
- **Pill** shows provider icons, remaining percentages, refresh, and an expand chevron. The chevron returns to the last expanded skin used in this session. Double-clicking the Card or Pill surface also toggles between them.

Drag the surface to move the gadget. To reorder accounts, open **Settings** and drag an account by its grip. Release to save the order or press Esc to cancel. Click the tray icon to show or hide the gadget. Right-click it for visibility, refresh, Settings, and Quit.

## Accounts and preferences

In Settings, add a provider to import its available default login or start a browser sign-in. Imported default profiles are read-only. Additional Codex and Claude accounts have their own CLI profiles. Removing an account clears its cached quota and keeps the profile on disk. Claude can use local Claude Desktop usage history. For Antigravity, the gadget checks the running daemon first, then tries the installed `agy` CLI.

Settings also controls Always on top, Start with Windows, and the Auto, Dark, and Light themes. Auto follows the Windows app theme. Preferences and account order are stored in `%APPDATA%\QuotaGadget\accounts.json`, cached quotas in the adjacent `cache.json`, and additional CLI profiles under `profiles`. Older configurations open in Card or Pill according to their saved collapsed state.

## Build and test

Use a Windows x64 Visual Studio Native Tools shell with MSVC and the Windows SDK, or the staged portable toolchain in this checkout.

~~~powershell
powershell -ExecutionPolicy Bypass -File build\build-cpp.ps1 -RenderPreviews obj\v1-previews
~~~

The script runs the native tests and writes `dist-v1\QuotaGadget.exe`. The preview option renders nine PNGs at 192 DPI using synthetic data, covering Card, Radial, Pill, and Settings in both themes plus a tray icon sheet. Omit the option for a regular build.

To inspect the gadget with synthetic data, point it at a separate settings file outside the normal application data folder. Isolated mode displays the sibling `cache.json`, skips live provider requests and sign-in, and saves preferences locally. The optional tray flag suppresses the notification icon.

~~~powershell
.\dist-v1\QuotaGadget.exe --isolated --config .\obj\sample\accounts.json --no-tray
~~~

QuotaGadget uses unofficial provider endpoints. Product names and logos belong to their respective owners.

[MIT License](LICENSE)
