#import "MacApp.h"
#include <cstdio>

using namespace qg;

int main(int argc, char** argv) {
    @autoreleasepool {
        try {
            [NSApplication sharedApplication];
            __attribute__((objc_precise_lifetime)) MacApp* app = [MacApp new];
            std::vector<std::wstring> args;
            std::vector<wchar_t*> pointers;
            for (int i = 0; i < argc; ++i) args.push_back(utf8ToWide(argv[i]));
            for (auto& arg : args) pointers.push_back(arg.data());
            app->options = parseAppOptions(argc, pointers.data());
            app->home = parentPath(app->options.config);
            app->cache = joinPath(app->home, L"cache.json");
            app->config = loadConfigFile(app->options.config);
            loadCacheFile(app->cache, app->config);
            app->schedule.emplace(nowEpochSeconds(), app->config.lastCliUpdateUtc,
                                  app->config.cliUpdateRetryUtc, app->config.cliUpdateRetryMask);
            [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
            NSApp.delegate = app;
            [NSApp run];
            return 0;
        } catch (const std::exception&) {
            std::fputs("Unable to open QuotaGadget. Check the arguments and settings directory.\n", stderr);
            return 1;
        }
    }
}
