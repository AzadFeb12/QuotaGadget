# QuotaGadget architecture

QuotaGadget shares a C++20 model and layout between a Windows x64 desktop widget and a macOS 13+ Universal menu-bar app.
It reads quota for configured CLI accounts and displays the latest results in
Normal and Compact views. Settings, cached quota, and isolated profiles live
under the gadget's application data directory.

## Dependency direction

```mermaid
flowchart TD
    App["Win32 or AppKit entry point"]
    UI["UI"]
    Providers["Providers"]
    Platform["Platform"]
    Core["Core"]
    App --> UI
    UI --> Providers
    Providers --> Platform
    Platform --> Core
```

An arrow points from a caller to a dependency. Modules can also use lower layers
directly. The build links the entry point and resources with the four layers.
The test executable connects the same layers to fixtures and offscreen rendering.

## macOS host

`src/mac` supplies the Objective-C++ AppKit entry point, CoreGraphics/CoreText renderer, and platform implementations. An `NSStatusItem` anchors a transient popover. The same layout regions drive drawing and hit testing, including the Settings face. Provider work runs off the main thread and returns results to the AppKit thread. Isolated mode uses the supplied fixture directory and disables discovery, sign-in, quota requests, and updates.

The Finder-launched app resolves CLI executables using the augmented child PATH. Service-specific Keychain queries use the system access controls. Configuration, cache, and owned profiles live under `~/Library/Application Support/QuotaGadget`. Launch at login uses ServiceManagement. `build/build-mac.sh` builds and verifies the signed Universal bundle from both architecture slices.

## Core

- `Types` defines providers, account identities, quota windows, and quota order.
  It supplies path-string and UTF conversion helpers.
- `Json` reads and writes the persistence and provider payload formats.
  Number conversion follows the C locale and preserves binary64 round trips.
- `Config` maps JSON to settings and cached quotas. It recognizes older
  preferences, retains unknown fields when rewriting settings, and matches
  cached rows to configured accounts. Legacy quota labels are normalized for display.
- `Scheduler` owns SemVer comparison, the periodic and per-provider CLI retry
  schedules, remaining percentages, and reset countdowns.

Core translation units reject Win32 headers at compile time. The shared layers never include AppKit host headers.

## Platform

- `Handles` owns Win32 handles and their matching cleanup functions. It also
  defines the cancellation event and scoped SRW lock guards.
- `FileSystem` resolves and validates isolated paths, supplies the application
  directory, and replaces settings and cache files through atomic writes.
- `Process` launches hidden children with an explicit handle list and a kill-on-close
  job object. It bounds command runtime, reads stdout in chunks, and exchanges
  JSON-RPC lines for provider handshakes.
- `ProcessDetection` checks running CLI identities before updates. `Http` owns
  WinHTTP requests. `System` handles the tray icon, theme preference,
  and Windows startup registration.

## Providers

`ProviderCommon` locates CLI executables and coordinates refresh, login, and
discovery. Provider modules interpret usage, identity, and tier responses.
Codex reads OAuth quota and can query the local CLI for an owned profile.
Claude uses OAuth and can read local Claude Desktop usage history.
Antigravity checks its local daemon, then uses the CLI and caches the tier.
The providers treat imported default credentials as read-only.
`CliUpdater` uses the same provider locks for version reads and updates.

## Workers and window state

Each native host owns one `AppModel` on its UI thread. The model loads settings and cache,
applies preference and account changes, and restores rows on a failed settings write.
It prepares sign-ins and CLI updates and merges typed worker results. A completed result
identifies the accounts to fetch next, including a manual refresh queued during a poll.

`WorkerTask` runs fetch, sign-in, discovery, and CLI update work on either host.
Windows uses `WorkerQueue` and posts `WM_APP + 1`. AppKit dispatches completion to the
main queue. Each job owns a cancellation source. Both hosts wait for outstanding
jobs at shutdown. A provider's exclusive `SrwLock` serializes refresh, sign-in, and update
operations. The Antigravity tier cache releases its own lock during CLI work and
checks a generation counter before accepting an in-flight result.

## Rendering and interaction

`GadgetLayout` and `SettingsLayout` build DIPs-based hit regions and draw commands.
`OverlayLayout` builds the shared tooltip and hover bar. Native renderers supply text measurement, and the window shells place the overlays. Tray and status-item summaries come from `GadgetLayout`.

`Renderer` draws Direct2D geometry and DirectWrite text. `Surface` presents a
premultiplied-alpha WARP swap chain through DirectComposition and uses a layered
window when composition is unavailable.

A mode change resizes with `SWP_NOREDRAW`, paints synchronously, and commits
composition before regular invalidation resumes. A rounded glass fill and
transparent corners define the perimeter. `TooltipWindow` uses a frameless
popup. It measures text with the same DirectWrite formats as the renderer,
fits it to the monitor, and places the popup clear of the owner where space allows.
The widget and tray share `PopupMenuWindow` for their context menus. It uses the
same renderer and glass surface, fits the anchor monitor's work area, and posts
the selected action to the gadget after dismissing.

## Native release

`build/build-cpp.ps1` compiles with MSVC `/MT`, treats warnings as errors, and
uses `/NODEFAULTLIB:libucrt.lib ucrt.lib` for the inbox Universal CRT.
The linker applies `/LTCG`, dead-code removal, and identical COMDAT folding.
Flat renderer caches and a flat child environment keep lookup code small.
Namespace-scope initialization avoids function-local static guards, and the
Windows build uses the inbox CRT for locale-independent JSON number conversion.
The embedded PNG and icon frames use lossless compression.
The resulting native PE must be smaller than 307,200 bytes.
The production image has standard Windows PE sections and imports only inbox DLLs.

The build runs `QuotaGadgetTests.exe` for unit tests. With `-RenderPreviews`, it
also runs that executable in preview mode to render 15 PNGs. These cover the
normal, hover, compact, Settings, and menu views in both themes, four tooltip
previews, and the tray icon sheet. Preview fixtures and PNG encoding stay with
the test executable.
