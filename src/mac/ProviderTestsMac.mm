#include "providers/CliUpdater.h"
#include "providers/ProviderCommon.h"
#include <cstdlib>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>

namespace qg::test {
namespace {
void require(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

struct Temporary {
    std::wstring root = joinPath(temporaryDirectory(), L"QuotaGadget-tests-" + randomPathId());
    Temporary() { require(createNewDirectory(root), "create private provider fixture"); }
    ~Temporary() { removeTemporaryTree(root); }
};

struct Variable {
    const char* name;
    std::optional<std::string> previous;
    Variable(const char* name, const std::wstring& value) : name(name) {
        if (const auto* current = getenv(name)) previous = current;
        require(setenv(name, wideToUtf8(value).c_str(), 1) == 0, "set fixture environment");
    }
    ~Variable() {
        if (previous) setenv(name, previous->c_str(), 1);
        else unsetenv(name);
    }
};

void script(const std::wstring& path, std::string_view body) {
    writeFileAtomic(path, std::string("#!/bin/sh\nset -eu\n") + std::string(body));
    require(chmod(wideToUtf8(path).c_str(), 0700) == 0, "make fixture executable");
}

constexpr auto auth = R"({"claudeAiOauth":{"accessToken":"synthetic","refreshToken":"synthetic-refresh"}})";
provider::Reply unauthorized(const wchar_t* host, const std::wstring& path, const std::wstring& headers,
                             const std::string& body, CancelToken) {
    require(std::wstring_view(host) == L"api.anthropic.com" && path == L"/api/oauth/usage" && body.empty() &&
                headers.find(L"Bearer synthetic\r\n") != headers.npos,
            "Claude sends only a usage request");
    return {401, {}};
}
Json unexpectedKeychain(const std::wstring&) {
    throw std::runtime_error("unexpected fixture Keychain lookup");
}
void testCredentials(const std::wstring& root) {
    const AccountSpec defaults{ProviderKind::Claude, defaultProfileDir(ProviderKind::Claude)};
    const auto file = joinPath(defaults.profileDir, L".credentials.json");
    writeFileAtomic(file, auth);
    const auto q = provider::fetchOAuth(defaults, root, {}, unauthorized, unexpectedKeychain);
    require(q.error == "Login expired — re-login" && readFileBytes(file) == auth, "default file stays read-only");
    require(unlink(wideToUtf8(file).c_str()) == 0, "remove fixture credentials");
    const auto expired = provider::fetchOAuth(defaults, root, {}, unauthorized, [](const std::wstring& profile) {
        require(profile.empty(), "default profile selects default Keychain service");
        return Json::parse(auth);
    });
    require(expired.error == q.error && !fileExists(file), "default Keychain stays read-only");

    const auto history = joinPath(root, L"Library/Application Support/Claude/plan-usage-history.json");
    writeFileAtomic(history, "{\"version\":2,\"samples\":[{\"org\":\"fixture\",\"u\":{\"fh\":32},\"t\":" +
                             std::to_string(nowEpochSeconds() * 1000) + "}]}");
    const auto absent = +[](const std::wstring&) { return Json{}; };
    const auto desktop = provider::fetchOAuth(defaults, root, {}, unauthorized, absent);
    require(desktop.windows.size() == 1 && desktop.windows[0].usedPercent == 32, "default desktop history fallback");
    const AccountSpec owned{ProviderKind::Claude, joinPath(root, L"profiles/00112233445566778899aabbccddeeff")};
    const auto isolated = provider::fetchOAuth(owned, root, {}, unauthorized, [](const std::wstring& profile) {
        require(fileName(profile) == L"00112233445566778899aabbccddeeff", "select isolated Keychain service");
        return Json::parse(auth);
    });
    require(isolated.error == q.error && !fileExists(joinPath(owned.profileDir, L".credentials.json")),
            "isolated Keychain never spills tokens into the profile");
    require(provider::fetchOAuth(owned, root, {}, unauthorized, absent).error == "Sign in to load quota",
            "isolated account never imports default desktop history");
    require(provider::fetchOAuth({ProviderKind::Claude, joinPath(root, L"other")}, root, {}, unauthorized,
                                 unexpectedKeychain).error == "Invalid profile", "reject foreign profile");
}

void testExecutables(const std::wstring& root, const std::wstring& bin) {
    const auto codex = joinPath(bin, L"codex");
    const auto npm = joinPath(bin, L"npm");
    const auto package = joinPath(root, L"lib/node_modules/@openai/codex/bin/codex.js");
    script(package, R"sh(
case "$1" in
    --version)
        if [ -e updated ]; then echo 'codex-cli 1.1.0'; else echo 'codex-cli 1.0.0'; fi ;;
    app-server)
        [ "$CODEX_HOME" = "$PWD" ]
        IFS= read -r hello
        case "$hello" in *initialize*) ;; *) exit 1 ;; esac
        echo '{"id":1,"result":{}}'
        IFS= read -r ready
        IFS= read -r request
        case "$request" in *account/rateLimits/read*) ;; *) exit 1 ;; esac
        echo '{"id":2,"result":{"accountId":"fixture","rateLimits":{"primary":{"usedPercent":42,"windowDurationMins":300}}}}' ;;
    *) exit 1 ;;
esac
)sh");
    script(npm, R"sh(
[ "$*" = 'install -g @openai/codex@latest' ]
[ "$npm_config_prefix/bin" = "$PWD" ]
: > updated
)sh");
    require(symlink(wideToUtf8(package).c_str(), wideToUtf8(codex).c_str()) == 0, "create fixture npm launcher");
    require(provider::findProviderCli(ProviderKind::Codex) == codex && provider::findExecutableOnPath(L"npm") == npm,
            "discover fixture launchers on PATH");
    const auto updated = cliUpdate::run({true, false, false}, {}, [](ProviderKind) { return false; })[0];
    require(updated.status == cliUpdate::CliUpdateStatus::Upgraded && updated.before == "1.0.0" &&
                updated.after == "1.1.0", "update a synthetic npm install within its own prefix");
    const AccountSpec account{ProviderKind::Codex, joinPath(root, L"profiles/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa")};
    writeFileAtomic(joinPath(account.profileDir, L"auth.json"), R"({"tokens":{"account_id":"fixture"}})");
    const auto quota = provider::fetchCodexCli(account, root, {});
    require(quota && quota->windows.size() == 1 && quota->windows[0].usedPercent == 42,
            "isolated Codex app-server pipe handshake");
    const auto installs = joinPath(root, L"Library/Application Support/Claude/claude-code");
    script(joinPath(installs, L"a/b/c/d/e/claude"), "exit 1\n");
    require(provider::findDesktopClaude().empty(), "ignore a Desktop installation below the depth limit");
    const auto claude = joinPath(installs, L"a/b/c/d/claude");
    script(claude, "exit 1\n");
    require(provider::findDesktopClaude() == claude && provider::desktopManaged(claude),
            "recognize a Desktop installation at the depth limit");
}

void testDaemon(const std::wstring& root) {
    const auto hub = joinPath(root, L"Library/Application Support/Antigravity/daemon/hub_fixture.json");
    Json record = Json::parse(R"({"csrfToken":"synthetic","httpPort":12345})");
    record.setNumber("pid", getpid());
    writeFileAtomic(hub, record.dump());
    require(provider::hasAntigravityDaemon(), "detect live daemon registration in Application Support");
    record.setNumber("pid", 0);
    writeFileAtomic(hub, record.dump());
    require(!provider::hasAntigravityDaemon(), "reject stale daemon registration");
}
} // namespace

void macProviderTests() {
    Temporary fixture;
    const auto bin = joinPath(fixture.root, L"bin");
    Variable home("HOME", fixture.root), path("PATH", L":relative:" + bin + L"::" + bin + L":");
    require(cliSearchPath().starts_with(bin + L":/opt/homebrew/bin:"), "skip empty, relative and duplicate PATH entries");
    testCredentials(fixture.root);
    testExecutables(fixture.root, bin);
    testDaemon(fixture.root);
    require(sameAccountEmail("Fixture@EXAMPLE.org", "fixture@example.org") && !sameAccountEmail("", "") &&
                !sameAccountEmail("fixture@a", "fixture@ab"), "ASCII account equality");
}
} // namespace qg::test
