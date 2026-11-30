# QuotaGadget

QuotaGadget displays remaining Codex, Claude Code, and Antigravity usage on the Windows desktop. It refreshes accounts concurrently every five minutes. Click the circular arrow for an immediate refresh, including the current Antigravity tier.

## Desktop controls

The expanded card shows remaining percentages and reset countdowns. Hover over a meter for its local reset time, a name for the full account label, or the saved-reset count for expiry dates. Drag an account header to reorder the cards. The chevron switches between the card and the compact pill.

The gear opens Settings in the same window. Add a provider to import its available default login or start a browser sign-in. Additional Codex and Claude accounts have their own CLI profile. Removing a row clears its cached quota and keeps the profile on disk. Settings also controls the theme, window stacking, and Windows startup. The tray icon shows or hides the gadget on click and offers Refresh and Quit on right-click.

The Auto theme follows the Windows app theme. The tray icon follows the taskbar theme independently.

## Data and providers

The gadget uses the existing accounts and cached quotas under %APPDATA%\QuotaGadget. It keeps additional CLI profiles under the profiles subdirectory. Imported default profiles are read-only. Codex and Claude need a valid provider sign-in for online quota requests. Claude can also use the local Claude Desktop usage history. Antigravity checks the running local daemon first, then tries the installed agy CLI.

## Build and test

Use a Windows x64 Visual Studio Native Tools shell with MSVC and the Windows SDK, or the staged portable toolchain in this checkout.

~~~powershell
powershell -ExecutionPolicy Bypass -File build\build-cpp.ps1 -RenderPreviews obj\v1-previews
~~~

The script runs the native tests, publishes the standalone x64 application to <code>dist-v1\QuotaGadget.exe</code>, and writes seven 192-DPI preview PNGs from synthetic data. Omit the preview option for a regular build.

To inspect the application with a separate settings file, run the command below with a path outside the normal application data folder. Isolated mode displays the sibling cache, skips live provider requests and sign-in, and saves preferences locally. The optional tray flag suppresses the notification icon.

~~~powershell
.\dist-v1\QuotaGadget.exe --isolated --config .\obj\sample\accounts.json --no-tray
~~~

QuotaGadget uses unofficial provider endpoints. Product names and logos belong to their respective owners.

[MIT License](LICENSE)
