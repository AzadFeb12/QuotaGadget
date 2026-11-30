#include <winsock2.h>
#include "ProviderFixtures.h"
#include <windows.h>
#include <objbase.h>
#include <array>
#include <chrono>
#include <stdexcept>
#include <thread>
#include <filesystem>

namespace qg::test {

namespace fs = std::filesystem;

#pragma comment(lib, "ws2_32.lib")

void providerLoginTests() {
    Temporary t;
    Variable profile(L"USERPROFILE", t.dir), path(L"PATH", t.dir / L"bin");
    fs::create_directory(t.dir / L"bin");
    const auto fake = t.dir / L"bin/codex.cmd";
    writeFileAtomic(fake, "@echo off\r\nif /i \"%CD%\" neq \"%CODEX_HOME%\" exit /b 1\r\nif /i \"%1\" neq "
                          "\"login\" exit /b 2\r\necho ok>success.txt\r\n");
    AccountSpec a{ProviderKind::Codex, (t.dir / L"profiles" / L"00112233445566778899aabbccddeeff").native()};
    check(login(a, t.dir, {}) && fs::exists(joinPath(a.profileDir, L"success.txt")), "isolated Codex login home");
    check(!login({ProviderKind::Codex, (t.dir / L".codex").native()}, t.dir, {}), "refuse default login write");
    writeFileAtomic(joinPath(a.profileDir, L"auth.json"), R"({"tokens":{"account_id":"synthetic-account-id"}})");
    writeFileAtomic(
        fake, "@echo off\r\nif /i \"%CD%\" neq \"%CODEX_HOME%\" exit /b 1\r\n"
              "if /i \"%1\" neq \"app-server\" exit /b 2\r\n"
              "\"%SystemRoot%\\System32\\WindowsPowerShell\\v1.0\\powershell.exe\" -NoProfile -NonInteractive "
              "-ExecutionPolicy Bypass -File \"%~dp0rpc-fixture.ps1\"\r\n");
    writeFileAtomic(t.dir / L"bin/rpc-fixture.ps1",
                    R"ps($ErrorActionPreference = 'Stop'
$hello = [Console]::ReadLine() | ConvertFrom-Json
if ($hello.id -ne 1 -or $hello.method -ne 'initialize') { exit 3 }
[Console]::WriteLine('{"id":1,"result":{}}')
$ready = [Console]::ReadLine() | ConvertFrom-Json
$request = [Console]::ReadLine() | ConvertFrom-Json
if ($ready.method -ne 'initialized' -or $request.id -ne 2 -or $request.method -ne 'account/rateLimits/read') { exit 4 }
[Console]::WriteLine('{"id":2,"result":{"rateLimits":{"primary":{"usedPercent":15,"windowDurationMins":300,"resetsAt":2000000000},"secondary":{"usedPercent":30,"windowDurationMins":10080},"planType":"pro"},"accountId":"synthetic-account-id"}}')
)ps");
    const auto quota = provider::fetchCodexCli(a, t.dir, {});
    check(quota && quota->windows.size() == 2 && quota->windows[0].name == "5h" &&
              quota->windows[0].usedPercent == 15 && quota->windows[1].name == "Week" && quota->tier == "Pro",
          "read rate limits over the isolated Codex CLI's JSON-RPC pipes");
    check(!provider::fetchCodexCli({ProviderKind::Codex, (t.dir / L".codex").native()}, t.dir, {}),
          "refuse to start a read for the default Codex profile");
    AccountSpec b{ProviderKind::Claude, a.profileDir};
    writeFileAtomic(joinPath(b.profileDir, L".claude.json"),
                    R"({"oauthAccount":{"emailAddress":"test@work.dev"}})");
    writeFileAtomic(joinPath(b.profileDir, L".credentials.json"), "\xef\xbb\xbf{}");
    auto unavailable = fetchQuota(b, t.dir, false, {});
    check(unavailable.windows.empty() && !unavailable.error.empty() && unavailable.email == "test@work.dev" &&
              localEmail(b, t.dir) == unavailable.email,
          "identity retained on unavailable quota");
    writeFileAtomic(fake, "@echo off\r\necho ready>running.txt\r\n\"%SystemRoot%\\System32\\ping.exe\" -n 20 "
                          "127.0.0.1 >nul\r\necho late>finished.txt\r\n");
    bool signedIn = true;
    CancelSource cancelLogin;
    std::jthread loginThread([&] { signedIn = login(a, t.dir, cancelLogin.token()); });
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    while (!fs::exists(joinPath(a.profileDir, L"running.txt")) && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    cancelLogin.requestStop();
    loginThread.join();
    check(!signedIn && fs::exists(joinPath(a.profileDir, L"running.txt")) &&
              !fs::exists(joinPath(a.profileDir, L"finished.txt")),
          "cancel running login");
}

} // namespace qg::test
