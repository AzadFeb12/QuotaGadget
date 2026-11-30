# QuotaGadget architecture

`src/app/main.cpp` connects four C++20 layers. Each layer includes headers from its own directory or a lower layer.

- **Core** defines account and quota values, the JSON codec, configuration and cache formats, and CLI update scheduling. Its translation units reject Win32 includes.
- **Platform** owns Win32 handles, cancellable process execution, file persistence, HTTP transport, and shell integration. It keeps platform calls out of the domain model.
- **Providers** decode quota responses and handle discovery, sign-in, and CLI updates. Each provider shares one exclusive SRW lock across refresh, sign-in, and updates. Imported credentials are read-only.
- **UI** builds the widget, settings, and tooltip layouts and draws them on a Direct2D surface. DirectComposition uses a WARP swap chain with a layered-window fallback. Mode changes resize with `SWP_NOREDRAW`, paint synchronously, and commit composition before normal invalidation resumes. Rounded glass is drawn as a single fill, with transparent corners. The tooltip uses the same surface in a frameless, nonactivating popup.

The window thread owns layout, account state, and cache writes. WorkerQueue starts typed fetch, sign-in, discovery, and CLI update jobs with `CreateThread`. Each job has its own cancellation event. The worker posts `WM_APP + 1` to its owner. The window joins the finished thread and uses `std::visit` to apply its variant result. Duplicate refreshes coalesce, with a queued manual refresh when requested during an automatic fetch.

The release build links the C++ runtime and vcruntime statically with `/MT`. It selects the Windows inbox Universal CRT with `/NODEFAULTLIB:libucrt.lib ucrt.lib`. Link-time optimization and identical COMDAT folding remove unused and duplicate code. The build tests the native code, then packs the linked PE with checksum-pinned UPX. The pack step preserves resources and relocations, verifies the packed file, and enforces the 307,200-byte ceiling before publishing `dist\QuotaGadget.exe`.
