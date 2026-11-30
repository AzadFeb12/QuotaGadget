#include "ui/GadgetWindow.h"
#include "ui/Preview.h"
#include <objbase.h>
#include <shellapi.h>

namespace qg {

int runApplication(HINSTANCE instance) {
    int argc = 0;
    auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 1;
    AppOptions options;
    try {
        options = parseAppOptions(argc, argv);
    } catch (...) {
        LocalFree(argv);
        return 2;
    }
    LocalFree(argv);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    int result = 1;
    const bool interactive = !options.isolated && options.previews.empty();
    try {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        if (!options.previews.empty())
            result = renderAllPreviews(options.previews);
        else {
            KernelHandle mutex(options.isolated ? nullptr
                                                : CreateMutexW(nullptr, FALSE, L"Local\\QuotaGadget.Desktop"));
            if (!options.isolated && (!mutex.value || GetLastError() == ERROR_ALREADY_EXISTS))
                result = mutex.value ? 0 : 1;
            else {
                GadgetWindow app(std::move(options));
                result = app.show(instance);
            }
        }
    } catch (...) {
        if (interactive)
            MessageBoxW(nullptr, L"Could not load gadget settings. Check accounts.json and reopen the gadget.",
                        L"QuotaGadget", MB_OK | MB_ICONERROR);
    }
    CoUninitialize();
    return result;
}

} // namespace qg

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    return qg::runApplication(instance);
}
