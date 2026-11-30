#include "CliUpdater.h"
#include "Layout.h"
#include "WinHandle.h"
#include <algorithm>
#include <chrono>
#include <objbase.h>
#include <thread>

namespace {
using namespace cliUpdate;
using namespace std::chrono_literals;
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
struct Fixture {
    fs::path root;
    Fixture() {
        GUID id{};
        wchar_t name[40]{};
        require(SUCCEEDED(CoCreateGuid(&id)) && StringFromGUID2(id,name,40), "create fixture ID");
        root=fs::temp_directory_path()/(std::wstring(L"quota-updater-")+name);
        fs::create_directory(root);
    }
    ~Fixture() { std::error_code error; fs::remove_all(root,error); }
    void write(const fs::path& relative, std::string_view data) const {
        auto file=root/relative;
        fs::create_directories(file.parent_path());
        writeAtomic(file,data);
    }
};
struct Env {
    const wchar_t* key;
    std::wstring saved;
    Env(const wchar_t* variable, const fs::path& path) : key(variable) {
        wchar_t buffer[32768]{};
        const auto size=GetEnvironmentVariableW(key,buffer,static_cast<DWORD>(std::size(buffer)));
        require(size<std::size(buffer) && SetEnvironmentVariableW(key,path.c_str()),"set fixture environment");
        saved.assign(buffer,size);
    }
    ~Env() { SetEnvironmentVariableW(key,saved.empty()?nullptr:saved.c_str()); }
};
bool neverBusy(Provider) { return false; }
bool alwaysBusy(Provider) { return true; }
int busyChecks{};
bool busyOnSecondCheck(Provider) { return ++busyChecks==2; }
}

void cliVersionTests() {
    require(parseVersion(Provider::Codex,"other output\r\n codex-cli 0.148.0-rc.10+SHA.01 \r\n")==
        "0.148.0-rc.10+SHA.01","Codex version and CRLF");
    require(parseVersion(Provider::Claude,"2.1.4 (Claude Code)\n")=="2.1.4","Claude version");
    require(parseVersion(Provider::Antigravity,"1.0.1-alpha+build.001")=="1.0.1-alpha+build.001","agy version");
    for (const auto* invalid : {"01.2.3", "1.2", "1.2.3.4", "1.2.3-", "1.2.3+", "1.2.3+abc+d",
                                "1.2.3-rc.01", "1.2.3-rc.", "1.2.3-rc..1", "1.2.3+ab_cd", "1.2.3+meta."})
        require(!parseVersion(Provider::Antigravity,invalid),"reject invalid semantic version");
    const std::string_view inOrder[]{"1.0.0-alpha","1.0.0-alpha.1","1.0.0-alpha.beta","1.0.0-beta",
        "1.0.0-beta.2","1.0.0-beta.11","1.0.0-rc.1","1.0.0","1.0.1","1.0.10","1.10.0",
        "2.0.0","999999999999999999999.0.0"};
    for (size_t i=1; i<std::size(inOrder); ++i)
        require(compareVersions(inOrder[i-1],inOrder[i])<0 && compareVersions(inOrder[i],inOrder[i-1])>0,
            "ascending Semantic Versioning precedence");
    require(compareVersions("1.2.3-rc.1+001","1.2.3-rc.1+release")==0 &&
        compareVersions("2.1.4","2.1.4+sha")==0,"build metadata does not affect precedence");
}

void cliProcessTests() {
    require(matchesProcess(Provider::Codex,L"CODEX.EXE") &&
        matchesProcess(Provider::Codex,L"codex-x86_64-pc-windows-msvc.exe") &&
        matchesProcess(Provider::Codex,L"codex-aarch64-pc-windows-msvc.exe"),"Codex native images");
    require(!matchesProcess(Provider::Codex,L"codex-editor.exe") &&
        !matchesProcess(Provider::Codex,L"node.exe"),"unrelated processes are not direct matches");
    require(matchesProcess(Provider::Claude,L"Claude.EXE") && !matchesProcess(Provider::Claude,L"agy.exe") &&
        matchesProcess(Provider::Antigravity,L"AGY.exe"),"provider-specific image names");
    require(matchesCodexNode(LR"(node.exe "C:\Program Files\node_modules\@OpenAI\Codex\bin\codex.js" exec)") &&
        matchesCodexNode(LR"(node.exe c:/npm/codex.js)") &&
        matchesCodexNode(LR"(node.exe "codex.js" exec)") &&
        matchesCodexNode(LR"(node.exe "codex" exec)"),"Codex node command lines");
    require(!matchesCodexNode(LR"(node.exe unrelated-codex.js)") &&
        !matchesCodexNode(LR"(node.exe server.js codex.json)"),"other node command lines");
}

void cliScheduleTests() {
    constexpr int64_t now=1'800'000'000;
    Schedule startup(now,0), recent(now,now-90), overdue(now,now-interval), future(now,now+90);
    require(startup.due()==now+startupDelay && overdue.due()==startup.due() && future.due()==startup.due() &&
        recent.due()==now+interval-90 && startup.targets(now)==Targets{} &&
        startup.targets(startup.due())==all,"startup, stale and recent updates");
    Results results;
    results[0].status=Status::UpToDate;
    results[1].status=Status::UpToDate;
    results[2].status=Status::SkippedInUse;
    auto partial=summarize(results);
    require(!partial.allInUse && partial.busy==Targets{false,false,true} &&
        partial.message==L"Skipped agy (in use) · 2 up to date","mixed status and pending target");
    startup.complete(now,true,partial);
    require(startup.due()==now+retryInterval && startup.fullDue==now+interval &&
        startup.targets(now+retryInterval)==partial.busy,"only the skipped CLI retries in one hour");
    results={};
    results[2].status=Status::SkippedInUse;
    results[1].status=Status::DesktopManaged;
    const auto busy=summarize(results);
    require(busy.allInUse,"missing and desktop-managed CLIs do not prevent all-in-use status");
    startup.complete(now+retryInterval,false,busy);
    require(startup.due()==now+2*retryInterval && startup.targets(now+interval)==all,
        "ongoing busy retry leaves regular cadence intact");
    results[2]={Status::Upgraded,"1.0.0","1.1.0"};
    auto upgrade=summarize(results);
    require(upgrade.message==L"Updated agy 1.0.0 → 1.1.0" && !upgrade.allInUse,"single upgrade includes versions");
    startup.complete(now+2*retryInterval,false,upgrade);
    require(startup.due()==now+interval,"successful retry clears busy state");
    results[2].status=Status::UpToDate;
    const auto clean=summarize(results);
    require(clean.message==L"CLIs up to date","clean pass summary");
    recent.complete(now,true,clean);
    require(recent.due()==now+interval,"clean full pass schedules next check in twelve hours");
}

void cliUpdateCommandTests() {
    Fixture fixture;
    Env path(L"PATH",fixture.root), local(L"LOCALAPPDATA",fixture.root/L"Local"),
        roaming(L"APPDATA",fixture.root/L"Roaming"), profile(L"USERPROFILE",fixture.root/L"Profile");
    constexpr Targets codex{true,false,false}, claude{false,true,false}, agy{false,false,true};
    fixture.write(L"codex.cmd","@echo off\r\nif /i not \"%~1\"==\"--version\" exit /b 8\r\n"
        "echo checked>codex-read.flag\r\nif exist npm-ran.flag (echo codex-cli 1.1.0) else (echo codex-cli 1.0.0)\r\n");
    fixture.write(L"node_modules/@openai/codex/bin/codex.js","synthetic fixture");
    fixture.write(L"npm.cmd","@echo off\r\nif /i not \"%*\"==\"install -g @openai/codex@latest\" exit /b 8\r\n"
        "if /i not \"%npm_config_prefix%\"==\"%CD%\" exit /b 9\r\necho updated>npm-ran.flag\r\n");
    require(run(codex,{},alwaysBusy)[0].status==Status::SkippedInUse &&
        !fs::exists(fixture.root/L"codex-read.flag"),"busy before version launches nothing");
    busyChecks=0;
    require(run(codex,{},busyOnSecondCheck)[0].status==Status::SkippedInUse && busyChecks==2 &&
        fs::exists(fixture.root/L"codex-read.flag") && !fs::exists(fixture.root/L"npm-ran.flag"),
        "recheck after version blocks npm");
    auto updated=run(codex,{},neverBusy)[0];
    require(updated.status==Status::Upgraded && updated.before=="1.0.0" && updated.after=="1.1.0" &&
        fs::exists(fixture.root/L"npm-ran.flag"),"npm uses launcher directory and expected arguments");
    fixture.write(L"Local/OpenAI/Codex/bin/codex.exe","synthetic desktop-managed fixture");
    fs::remove(fixture.root/L"codex.cmd");
    require(run(codex,{},neverBusy)[0].status==Status::DesktopManaged,"desktop-managed install is excluded");
    require(run(claude,{},neverBusy)[1].status==Status::NotFound,"missing install");
    fixture.write(L"claude.cmd","@echo off\r\nif /i \"%~1\"==\"--version\" (echo 2.1.4 ^(Claude Code^)& exit /b 0)\r\n"
        "if /i not \"%~1\"==\"update\" exit /b 8\r\nexit /b 0\r\n");
    require(run(claude,{},neverBusy)[1].status==Status::UpToDate,"unchanged Claude version");
    fixture.write(L"agy.cmd","@echo off\r\nif /i \"%~1\"==\"--version\" (echo 1.2.3& exit /b 0)\r\n"
        "if /i not \"%~1\"==\"update\" exit /b 8\r\necho running>agy-running.flag\r\n:wait\r\ngoto wait\r\n");
    Results cancelled;
    std::jthread worker([&](std::stop_token stop) { cancelled=run(agy,stop,neverBusy); });
    const auto start=std::chrono::steady_clock::now();
    while (!fs::exists(fixture.root/L"agy-running.flag") && std::chrono::steady_clock::now()-start<3s)
        std::this_thread::sleep_for(20ms);
    require(fs::exists(fixture.root/L"agy-running.flag"),"agy update has started");
    require(run(agy,{},neverBusy)[2].status==Status::SkippedInUse,"provider gate skips a concurrent update");
    worker.request_stop();
    worker.join();
    require(cancelled[2].status==Status::Failed && std::chrono::steady_clock::now()-start<5s,
        "cancellation promptly tears down the active CLI job");
    fixture.write(L"agy.cmd","@echo off\r\nif /i \"%~1\"==\"--version\" (echo 1.2.3& exit /b 0)\r\nexit /b 9\r\n");
    require(run(agy,{},neverBusy)[2].status==Status::Failed,"nonzero updater exit is a failure");
}

void cliSettingsTests() {
    Fixture fixture;
    const auto file=fixture.root/L"config.json";
    auto config=loadConfig(file);
    require(config.autoUpdateClis && !config.lastCliUpdateUtc,"default updater settings");
    config.autoUpdateClis=false;
    config.lastCliUpdateUtc=1'800'000'000;
    config.cliUpdateRetryUtc=config.lastCliUpdateUtc+retryInterval;
    config.cliUpdateRetryMask=4;
    saveConfig(file,config);
    config=loadConfig(file);
    require(!config.autoUpdateClis && config.lastCliUpdateUtc==1'800'000'000,"persist toggle and update time");
    const Schedule restored(config.lastCliUpdateUtc+60,config.lastCliUpdateUtc,
        config.cliUpdateRetryUtc,config.cliUpdateRetryMask);
    require(restored.due()==config.lastCliUpdateUtc+retryInterval &&
        restored.targets(restored.due())==Targets{false,false,true},"mixed pass retry survives a restart");
    auto hasAction=[](const Layout& layout,Action action) {
        return std::any_of(layout.regions.begin(),layout.regions.end(),[&](const Region& item) { return item.hit.action==action; });
    };
    View view;
    view.face=Face::Settings;
    auto layout=makeLayout(config,view);
    require(hasAction(layout,Action::AutoUpdateClis) && hasAction(layout,Action::UpdateClis),"manual check works with auto off");
    view.updatingClis=true;
    layout=makeLayout(config,view);
    require(!hasAction(layout,Action::UpdateClis) &&
        std::any_of(layout.items.begin(),layout.items.end(),[](const Item& item) { return item.text==L"Updating…"; }),
        "update button is disabled while active");
    view.face=Face::Gadget;
    for (bool compact : {false,true}) {
        config.compact=compact;
        layout=makeLayout(config,view);
        require(!hasAction(layout,Action::AutoUpdateClis) && !hasAction(layout,Action::UpdateClis),
            "Radial modes have no CLI update controls");
    }
}
