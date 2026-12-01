#include "providers/CliUpdater.h"
#include "platform/FileSystem.h"
#include "ui/Layout.h"
#include "platform/Handles.h"
#include <algorithm>
#include <chrono>
#ifdef _WIN32
#include <objbase.h>
#endif
#include <thread>
#include <filesystem>

namespace qg::test {

namespace fs = std::filesystem;

namespace {
using namespace cliUpdate;
using namespace std::chrono_literals;
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
struct Fixture {
    fs::path root;
    Fixture() {
#ifdef _WIN32
        GUID id{};
        wchar_t name[40]{};
        require(SUCCEEDED(CoCreateGuid(&id)) && StringFromGUID2(id, name, 40), "create fixture ID");
        root = fs::temp_directory_path() / (std::wstring(L"quota-updater-") + name);
#else
        root = fs::canonical(fs::temp_directory_path()) / wideToUtf8(randomPathId());
#endif
        fs::create_directory(root);
    }
    ~Fixture() {
        std::error_code error;
        fs::remove_all(root, error);
    }
    void write(const fs::path& relative, std::string_view data) const {
        auto file = root / relative;
        fs::create_directories(file.parent_path());
        writeFileAtomic(file.wstring(), data);
    }
};
#ifdef _WIN32
struct Env {
    const wchar_t* key;
    std::wstring saved;
    Env(const wchar_t* variable, const fs::path& path) : key(variable) {
        wchar_t buffer[32768]{};
        const auto size = GetEnvironmentVariableW(key, buffer, static_cast<DWORD>(std::size(buffer)));
        require(size < std::size(buffer) && SetEnvironmentVariableW(key, path.c_str()), "set fixture environment");
        saved.assign(buffer, size);
    }
    ~Env() { SetEnvironmentVariableW(key, saved.empty() ? nullptr : saved.c_str()); }
};
bool neverBusy(ProviderKind) {
    return false;
}
bool alwaysBusy(ProviderKind) {
    return true;
}
int busyChecks{};
bool busyOnSecondCheck(ProviderKind) {
    return ++busyChecks == 2;
}
#endif
} // namespace

void cliVersionTests() {
    require(parseCliVersion(ProviderKind::Codex, "other output\r\n codex-cli 0.148.0-rc.10+SHA.01 \r\n") ==
                "0.148.0-rc.10+SHA.01",
            "Codex version and CRLF");
    require(parseCliVersion(ProviderKind::Claude, "2.1.4 (Claude Code)\n") == "2.1.4", "Claude version");
    require(parseCliVersion(ProviderKind::Antigravity, "1.0.1-alpha+build.001") == "1.0.1-alpha+build.001",
            "agy version");
    for (const auto* invalid : {"01.2.3", "1.2", "1.2.3.4", "1.2.3-", "1.2.3+", "1.2.3+abc+d", "1.2.3-rc.01",
                                "1.2.3-rc.", "1.2.3-rc..1", "1.2.3+ab_cd", "1.2.3+meta."})
        require(!parseCliVersion(ProviderKind::Antigravity, invalid), "reject invalid semantic version");
    const std::string_view inOrder[]{"1.0.0-alpha",
                                     "1.0.0-alpha.1",
                                     "1.0.0-alpha.beta",
                                     "1.0.0-beta",
                                     "1.0.0-beta.2",
                                     "1.0.0-beta.11",
                                     "1.0.0-rc.1",
                                     "1.0.0",
                                     "1.0.1",
                                     "1.0.10",
                                     "1.10.0",
                                     "2.0.0",
                                     "999999999999999999999.0.0"};
    for (size_t i = 1; i < std::size(inOrder); ++i)
        require(compareSemVer(inOrder[i - 1], inOrder[i]) < 0 && compareSemVer(inOrder[i], inOrder[i - 1]) > 0,
                "ascending Semantic Versioning precedence");
    require(compareSemVer("1.2.3-rc.1+001", "1.2.3-rc.1+release") == 0 && compareSemVer("2.1.4", "2.1.4+sha") == 0,
            "build metadata does not affect precedence");
}

void cliProcessTests() {
    require(matchesProcess(ProviderKind::Codex, L"CODEX.EXE") &&
                matchesProcess(ProviderKind::Codex, L"codex-x86_64-pc-windows-msvc.exe") &&
                matchesProcess(ProviderKind::Codex, L"codex-aarch64-pc-windows-msvc.exe"),
            "Codex native images");
    require(!matchesProcess(ProviderKind::Codex, L"codex-editor.exe") &&
                !matchesProcess(ProviderKind::Codex, L"node.exe"),
            "unrelated processes are not direct matches");
    require(matchesProcess(ProviderKind::Claude, L"Claude.EXE") &&
                !matchesProcess(ProviderKind::Claude, L"agy.exe") &&
                matchesProcess(ProviderKind::Antigravity, L"AGY.exe"),
            "provider-specific image names");
    require(matchesCodexNode(LR"(node.exe "C:\Program Files\node_modules\@OpenAI\Codex\bin\codex.js" exec)") &&
                matchesCodexNode(LR"(node.exe c:/npm/codex.js)") &&
                matchesCodexNode(LR"(node.exe "codex.js" exec)") && matchesCodexNode(LR"(node.exe "codex" exec)"),
            "Codex node command lines");
    require(!matchesCodexNode(LR"(node.exe unrelated-codex.js)") &&
                !matchesCodexNode(LR"(node.exe server.js codex.json)"),
            "other node command lines");
}

void cliScheduleTests() {
    constexpr int64_t now = 1'800'000'000;
    CliUpdateSchedule startup(now, 0), recent(now, now - 90), overdue(now, now - interval), future(now, now + 90);
    require(startup.due() == now + startupDelay && overdue.due() == startup.due() &&
                future.due() == startup.due() && recent.due() == now + interval - 90 &&
                startup.targets(now) == Targets{} && startup.targets(startup.due()) == all,
            "startup, stale and recent updates");
    Results results;
    results[0].status = CliUpdateStatus::UpToDate;
    results[1].status = CliUpdateStatus::UpToDate;
    results[2].status = CliUpdateStatus::SkippedInUse;
    auto partial = summarizeCliUpdates(results);
    require(!partial.allInUse && partial.busy == Targets{false, false, true} &&
                partial.message == L"Skipped agy (in use) · 2 up to date",
            "mixed status and pending target");
    startup.complete(now, true, partial);
    require(startup.due() == now + retryInterval && startup.fullDue == now + interval &&
                startup.targets(now + retryInterval) == partial.busy,
            "only the skipped CLI retries in one hour");
    results = {};
    results[2].status = CliUpdateStatus::SkippedInUse;
    results[1].status = CliUpdateStatus::DesktopManaged;
    const auto busy = summarizeCliUpdates(results);
    require(busy.allInUse, "missing and desktop-managed CLIs do not prevent all-in-use status");
    startup.complete(now + retryInterval, false, busy);
    require(startup.due() == now + 2 * retryInterval && startup.targets(now + interval) == all,
            "ongoing busy retry leaves regular cadence intact");
    results[2] = {CliUpdateStatus::Upgraded, "1.0.0", "1.1.0"};
    auto upgrade = summarizeCliUpdates(results);
    require(upgrade.message == L"Updated agy 1.0.0 → 1.1.0" && !upgrade.allInUse,
            "single upgrade includes versions");
    startup.complete(now + 2 * retryInterval, false, upgrade);
    require(startup.due() == now + interval, "successful retry clears busy state");
    results[2].status = CliUpdateStatus::UpToDate;
    const auto clean = summarizeCliUpdates(results);
    require(clean.message == L"CLIs up to date", "clean pass summary");
    recent.complete(now, true, clean);
    require(recent.due() == now + interval, "clean full pass schedules next check in twelve hours");
}

#ifdef _WIN32
void cliUpdateCommandTests() {
    Fixture fixture;
    Env path(L"PATH", fixture.root), local(L"LOCALAPPDATA", fixture.root / L"Local"),
        roaming(L"APPDATA", fixture.root / L"Roaming"), profile(L"USERPROFILE", fixture.root / L"Profile");
    constexpr Targets codex{true, false, false}, claude{false, true, false}, agy{false, false, true};
    fixture.write(L"codex.cmd", "@echo off\r\nif /i not \"%~1\"==\"--version\" exit /b 8\r\n"
                                "echo checked>codex-read.flag\r\nif exist npm-ran.flag (echo codex-cli 1.1.0) "
                                "else (echo codex-cli 1.0.0)\r\n");
    fixture.write(L"node_modules/@openai/codex/bin/codex.js", "synthetic fixture");
    fixture.write(L"npm.cmd",
                  "@echo off\r\nif /i not \"%*\"==\"install -g @openai/codex@latest\" exit /b 8\r\n"
                  "if /i not \"%npm_config_prefix%\"==\"%CD%\" exit /b 9\r\necho updated>npm-ran.flag\r\n");
    require(run(codex, {}, alwaysBusy)[0].status == CliUpdateStatus::SkippedInUse &&
                !fs::exists(fixture.root / L"codex-read.flag"),
            "busy before version launches nothing");
    busyChecks = 0;
    require(run(codex, {}, busyOnSecondCheck)[0].status == CliUpdateStatus::SkippedInUse && busyChecks == 2 &&
                fs::exists(fixture.root / L"codex-read.flag") && !fs::exists(fixture.root / L"npm-ran.flag"),
            "recheck after version blocks npm");
    auto updated = run(codex, {}, neverBusy)[0];
    require(updated.status == CliUpdateStatus::Upgraded && updated.before == "1.0.0" && updated.after == "1.1.0" &&
                fs::exists(fixture.root / L"npm-ran.flag"),
            "npm uses launcher directory and expected arguments");
    fixture.write(L"Local/OpenAI/Codex/bin/codex.exe", "synthetic desktop-managed fixture");
    fs::remove(fixture.root / L"codex.cmd");
    require(run(codex, {}, neverBusy)[0].status == CliUpdateStatus::DesktopManaged,
            "desktop-managed install is excluded");
    require(run(claude, {}, neverBusy)[1].status == CliUpdateStatus::NotFound, "missing install");
    fixture.write(L"claude.cmd",
                  "@echo off\r\nif /i \"%~1\"==\"--version\" (echo 2.1.4 ^(Claude Code^)& exit /b 0)\r\n"
                  "if /i not \"%~1\"==\"update\" exit /b 8\r\nexit /b 0\r\n");
    require(run(claude, {}, neverBusy)[1].status == CliUpdateStatus::UpToDate, "unchanged Claude version");
    fixture.write(
        L"agy.cmd",
        "@echo off\r\nif /i \"%~1\"==\"--version\" (echo 1.2.3& exit /b 0)\r\n"
        "if /i not \"%~1\"==\"update\" exit /b 8\r\necho running>agy-running.flag\r\n:wait\r\ngoto wait\r\n");
    Results cancelled;
    CancelSource cancellation;
    std::jthread worker([&] { cancelled = run(agy, cancellation.token(), neverBusy); });
    const auto start = std::chrono::steady_clock::now();
    while (!fs::exists(fixture.root / L"agy-running.flag") && std::chrono::steady_clock::now() - start < 3s)
        std::this_thread::sleep_for(20ms);
    require(fs::exists(fixture.root / L"agy-running.flag"), "agy update has started");
    require(run(agy, {}, neverBusy)[2].status == CliUpdateStatus::SkippedInUse,
            "provider gate skips a concurrent update");
    cancellation.requestStop();
    worker.join();
    require(cancelled[2].status == CliUpdateStatus::Failed && std::chrono::steady_clock::now() - start < 5s,
            "cancellation promptly tears down the active CLI job");
    fixture.write(L"agy.cmd",
                  "@echo off\r\nif /i \"%~1\"==\"--version\" (echo 1.2.3& exit /b 0)\r\nexit /b 9\r\n");
    require(run(agy, {}, neverBusy)[2].status == CliUpdateStatus::Failed, "nonzero updater exit is a failure");
}

#endif
void cliSettingsTests() {
    Fixture fixture;
    const auto file = (fixture.root / L"config.json").wstring();
    auto config = loadConfigFile(file);
    require(config.autoUpdateClis && !config.lastCliUpdateUtc, "default updater settings");
    config.autoUpdateClis = false;
    config.lastCliUpdateUtc = 1'800'000'000;
    config.cliUpdateRetryUtc = config.lastCliUpdateUtc + retryInterval;
    config.cliUpdateRetryMask = 4;
    saveConfigFile(file, config);
    config = loadConfigFile(file);
    require(!config.autoUpdateClis && config.lastCliUpdateUtc == 1'800'000'000, "persist toggle and update time");
    const CliUpdateSchedule restored(config.lastCliUpdateUtc + 60, config.lastCliUpdateUtc,
                                     config.cliUpdateRetryUtc, config.cliUpdateRetryMask);
    require(restored.due() == config.lastCliUpdateUtc + retryInterval &&
                restored.targets(restored.due()) == Targets{false, false, true},
            "mixed pass retry survives a restart");
    auto hasAction = [](const Layout& layout, Action action) {
        return std::any_of(layout.regions.begin(), layout.regions.end(),
                           [&](const Region& item) { return item.hit.action == action; });
    };
    View view;
    view.face = Face::Settings;
    auto layout = makeLayout(config, view);
    require(hasAction(layout, Action::AutoUpdateClis) && hasAction(layout, Action::UpdateClis),
            "manual check works with auto off");
    const auto control = [&](Action action) {
        const auto region = std::find_if(layout.regions.begin(), layout.regions.end(),
                                         [&](const Region& item) { return item.hit.action == action; });
        require(region != layout.regions.end(), "settings control exists");
        return region->rect;
    };
    const auto autoRow = control(Action::AutoUpdateClis);
    const auto preference = control(Action::StartWithWindows);
    const auto update = control(Action::UpdateClis);
    const auto toggle = [&](const Rect& row) {
        const auto item = std::find_if(layout.items.begin(), layout.items.end(), [&](const Item& child) {
            return child.mark == Mark::Box && child.rect.w == 32 && child.rect.h == 18 &&
                   child.rect.y == row.y + 8;
        });
        require(item != layout.items.end(), "settings toggle exists");
        return item->rect;
    };
    require(toggle(autoRow).x == toggle(preference).x &&
                toggle(autoRow).x + toggle(autoRow).w == update.x + update.w && update.y >= autoRow.y + autoRow.h,
            "CLI controls share the other settings toggles' right edge on separate rows");
    view.updatingClis = true;
    layout = makeLayout(config, view);
    require(!hasAction(layout, Action::UpdateClis) &&
                std::any_of(layout.items.begin(), layout.items.end(),
                            [](const Item& item) { return item.text == L"Updating…"; }),
            "update button is disabled while active");
    view.face = Face::Gadget;
    for (bool compact : {false, true}) {
        config.compact = compact;
        layout = makeLayout(config, view);
        require(!hasAction(layout, Action::AutoUpdateClis) && !hasAction(layout, Action::UpdateClis),
                "Radial modes have no CLI update controls");
    }
}

} // namespace qg::test
