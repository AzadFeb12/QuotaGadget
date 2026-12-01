#include "platform/FileSystem.h"
#include "platform/Http.h"
#include "platform/Process.h"
#include <arpa/inet.h>
#include <cstdlib>
#include <future>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

namespace qg::test {
namespace {
void require(bool good, const char* reason) {
    if (!good) throw std::runtime_error(reason);
}
template <class F> void rejects(F operation, const char* reason) {
    try { operation(); } catch (const std::exception&) { return; }
    throw std::runtime_error(reason);
}
struct Fixture {
    std::wstring root = joinPath(temporaryDirectory(), L"quota-fixture-" + randomPathId());
    std::optional<std::string> oldHome;
    Fixture() {
        if (auto original = getenv("HOME")) oldHome = original;
        createDirectories(root);
        require(setenv("HOME", wideToUtf8(root).c_str(), 1) == 0, "set fixture home");
    }
    ~Fixture() {
        if (oldHome) setenv("HOME", oldHome->c_str(), 1);
        else unsetenv("HOME");
        removeTemporaryTree(root);
    }
};
AppOptions options(std::vector<std::wstring> args) {
    std::vector<wchar_t*> argv;
    for (auto& arg : args) argv.push_back(arg.data());
    return parseAppOptions(static_cast<int>(argv.size()), argv.data());
}
void filesAndFlags(const Fixture& f) {
    const auto data = joinPath(f.root, L"fixture data");
    const auto path = joinPath(data, L"settings.json");
    auto isolated = options({L"QuotaGadget", L"--isolated", L"--config", path, L"--no-tray"});
    require(isolated.isolated && isolated.noTray && isolated.config == path, "parse isolated startup");
    require(options({L"QuotaGadget"}).config == joinPath(f.root, L"Library/Application Support/QuotaGadget/accounts.json"),
            "default Application Support path");
    rejects([&] { options({L"q", L"--no-tray"}); }, "reject invisible normal launch");
    rejects([&] { options({L"q", L"--config", path}); }, "require isolated config flag");
    rejects([&] { options({L"q", L"--isolated", L"--config", joinPath(f.root, L".codex/auth.json")}); },
            "reject default credential destination");
    rejects([&] { options({L"q", L"--isolated", L"--config", joinPath(data, L"CACHE.JSON")}); },
            "reject cache path collision");
    writeFileAtomic(path, R"({"accounts":[],"future":"kept"})");
    auto config = loadConfigFile(path);
    config.startWithWindows = true;
    saveConfigFile(path, config);
    require(loadConfigFile(path).startWithWindows && Json::parse(readFileBytes(path))["future"].text() == "kept",
            "persist login setting and unknown fields");
    struct stat info{};
    require(!stat(wideToUtf8(path).c_str(), &info) && (info.st_mode & 0777) == 0600, "private file mode");
    require(!stat(wideToUtf8(data).c_str(), &info) && (info.st_mode & 0777) == 0700, "private directory mode");

    const auto profiles = joinPath(data, L"profiles");
    const auto leaf = randomPathId();
    const auto profile = joinPath(profiles, leaf);
    require(ownedProfilePath(data, profile), "accept new owned profile");
    createDirectories(profile);
    require(ownedProfilePath(data, profile), "accept canonical owned profile");
    const auto alias = joinPath(profiles, randomPathId());
    require(symlink(wideToUtf8(profile).c_str(), wideToUtf8(alias).c_str()) == 0, "make profile symlink");
    bool observed = false;
    visitDirectory(profiles, [&](const DirectoryEntry& entry) {
        if (entry.name == fileName(alias)) observed = entry.reparsePoint;
    });
    require(observed && !ownedProfilePath(data, alias) && !isSafeIsolatedPath(joinPath(alias, L"entry")),
            "detect symlink in directory visit and owned path");
    rejects([&] { writeFileAtomic(joinPath(alias, L"entry"), "discard"); }, "reject redirected write");
    const auto joined = joinPath(data, L"link");
    require(symlink(wideToUtf8(path).c_str(), wideToUtf8(joined).c_str()) == 0, "make leaf symlink");
    rejects([&] { writeFileAtomic(joined, "discard"); }, "reject symlink destination");
    require(!fileExists(joinPath(profile, L"entry")) && Json::parse(readFileBytes(path))["future"].text() == "kept",
            "preserve targets of rejected writes");
}
void childProcesses(const Fixture& f) {
    auto cli = joinPath(f.root, L"fixture CLI");
    auto script = [&](std::string_view source) {
        writeFileAtomic(cli, std::string("#!/bin/sh\n") + std::string(source));
        require(!chmod(wideToUtf8(cli).c_str(), 0700), "make fixture executable");
    };
    script("printf '%s|%s|%s' \"$QG_INPUT\" \"$PWD\" \"$PATH\"\n");
    auto env = runHiddenProcess(cli, ProcessMode::Usage, f.root, {{L"QG_INPUT", L"value with space"}}, L"", {});
    require(env && env->starts_with("value with space|" + wideToUtf8(f.root) + "|") &&
                env->find("/opt/homebrew/bin") != env->npos && env->find("/.volta/bin") != env->npos,
            "child executable path, cwd and Finder environment");
    script(R"(read -r first
[ "$first" = 'hello' ] || exit 1
printf '%s\n' '{"method":"notice"}' '{"id":1,"result":{"ok":true}}'
read -r second
[ "$second" = 'query' ] || exit 1
printf '%s\n' '{"id":2,"result":{"answer":42}}'
)");
    const RpcHandshake rpc{"hello", [](const Json& json, const std::wstring&) -> std::optional<std::string> {
        if (json["ok"].flag()) return "query";
        return {};
    }};
    auto answer = runHiddenProcess(cli, ProcessMode::Usage, f.root, {}, L"", {}, GetTickCount64() + 5000, &rpc);
    require(answer && Json::parse(*answer)["answer"].number() == 42, "exchange RPC lines and skip notifications");

    script("(/bin/sleep 1; echo escaped > child-finished) &\necho yes > ready\nwait\n");
    CancelSource cancel;
    auto result = std::async(std::launch::async, [&] {
        return runHiddenProcess(cli, ProcessMode::Update, f.root, {}, L"", cancel.token(), GetTickCount64() + 5000);
    });
    const auto until = GetTickCount64() + 3000;
    const auto ready = joinPath(f.root, L"ready");
    while (!fileExists(ready) && GetTickCount64() < until) CancelToken{}.wait(10);
    cancel.requestStop();
    require(fileExists(ready) && !result.get() && cancel.token().wait(1000), "interrupt running process");
    script("exec /bin/sleep 3\n");
    const auto start = GetTickCount64();
    require(!runHiddenProcess(cli, ProcessMode::Usage, f.root, {}, L"", {}, start + 100) &&
                GetTickCount64() - start < 2000, "enforce subprocess deadline");
    CancelToken{}.wait(1050);
    require(!fileExists(joinPath(f.root, L"child-finished")), "stop cancelled subprocess descendants");
    require(matchesProcess(ProviderKind::Codex, L"codex-aarch64-apple-darwin") &&
                matchesProcess(ProviderKind::Claude, L"claude") && matchesProcess(ProviderKind::Antigravity, L"agy") &&
                !matchesProcess(ProviderKind::Codex, L"Codex") && !matchesProcess(ProviderKind::Claude, L"node"),
            "distinguish CLI images from desktop apps");
    const auto installed = joinPath(f.root, L"native/versions/2.1.0");
    const auto launcher = joinPath(f.root, L".local/bin/claude");
    writeFileAtomic(installed, "fixture");
    createDirectories(parentPath(launcher));
    require(!symlink(wideToUtf8(installed).c_str(), wideToUtf8(launcher).c_str()), "link versioned Claude CLI");
    require(matchesProcess(ProviderKind::Claude, installed) &&
                !matchesProcess(ProviderKind::Claude, joinPath(f.root, L"another/versions/2.1.0")),
            "recognize the installed Claude executable behind its launcher");
}
struct Socket {
    int fd;
    ~Socket() { if (fd >= 0) close(fd); }
};
void loopback() {
    Socket server{socket(AF_INET, SOCK_STREAM, 0)};
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_len = sizeof(addr);
    socklen_t size = sizeof(addr);
    require(server.fd >= 0 && bind(server.fd, reinterpret_cast<sockaddr*>(&addr), size) == 0 &&
                getsockname(server.fd, reinterpret_cast<sockaddr*>(&addr), &size) == 0 && listen(server.fd, 1) == 0,
            "listen on ephemeral loopback port");
    auto serve = std::async(std::launch::async, [&] {
        pollfd ready{server.fd, POLLIN, 0};
        if (poll(&ready, 1, 5000) <= 0) return false;
        Socket client{accept(server.fd, nullptr, nullptr)};
        if (client.fd < 0) return false;
        const timeval wait{2, 0};
        setsockopt(client.fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof(wait));
        int one = 1;
        setsockopt(client.fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
        std::string request;
        char part[1024];
        while (request.find("\r\n\r\n") == request.npos && request.size() < 8192) {
            auto n = recv(client.fd, part, sizeof(part), 0);
            if (n <= 0) return false;
            request.append(part, static_cast<size_t>(n));
        }
        constexpr std::string_view reply = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
                                           "Content-Length: 11\r\nConnection: close\r\n\r\n{\"ok\":true}";
        return send(client.fd, reply.data(), reply.size(), 0) == static_cast<ssize_t>(reply.size()) &&
               request.starts_with("GET /fixture ");
    });
    auto response = loopbackRequest(ntohs(addr.sin_port), false, L"/fixture", L"", "", {});
    require(serve.get() && response.status == 200 && response.data["ok"].flag(), "read local daemon JSON");
}
} // namespace
void macPlatformTests() {
    Fixture fixture;
    filesAndFlags(fixture);
    childProcesses(fixture);
    loopback();
}
} // namespace qg::test
