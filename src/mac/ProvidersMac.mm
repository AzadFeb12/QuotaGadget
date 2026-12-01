#include "ProvidersMac.h"
#include "providers/ProviderCommon.h"
#include "platform/Process.h"
#include <CommonCrypto/CommonDigest.h>
#import <Foundation/Foundation.h>
#import <Security/Security.h>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

namespace qg {
namespace {
NSDictionary* passwordQuery(NSString* service, bool data) {
    return @{(__bridge id)kSecClass: (__bridge id)kSecClassGenericPassword,
             (__bridge id)kSecAttrService: service,
             (__bridge id)kSecMatchLimit: (__bridge id)kSecMatchLimitOne,
             (__bridge id)kSecReturnData: @(data)};
}

Json readService(NSString* service) {
    CFTypeRef item = nullptr;
    if (SecItemCopyMatching((__bridge CFDictionaryRef)passwordQuery(service, true), &item) != errSecSuccess)
        return {};
    struct Release {
        CFTypeRef value;
        ~Release() { CFRelease(value); }
    } release{item};
    if (CFGetTypeID(item) != CFDataGetTypeID()) return {};
    auto data = static_cast<CFDataRef>(item);
    const auto size = CFDataGetLength(data);
    if (size <= 0 || size > 1024 * 1024) return {};
    try {
        return provider::parseFileBytes({reinterpret_cast<const char*>(CFDataGetBytePtr(data)),
                                         static_cast<size_t>(size)});
    } catch (const std::exception&) {
        return {};
    }
}
} // namespace

char mac::lowerAscii(char c) noexcept {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
}

bool mac::isExecutable(const std::wstring& path) {
    const auto bytes = wideToUtf8(path);
    struct stat info{};
    return stat(bytes.c_str(), &info) == 0 && S_ISREG(info.st_mode) && access(bytes.c_str(), X_OK) == 0;
}

std::wstring provider::findExecutableOnPath(const std::wstring& name) {
    const auto paths = cliSearchPath();
    std::wstring_view remaining(paths);
    while (!remaining.empty()) {
        const auto colon = remaining.find(L':');
        const auto dir = remaining.substr(0, colon);
        if (dir.starts_with(L"/")) {
            auto candidate = joinPath(dir, name);
            if (mac::isExecutable(candidate)) return candidate;
        }
        if (colon == remaining.npos) break;
        remaining.remove_prefix(colon + 1);
    }
    return {};
}

std::wstring provider::findProviderCli(ProviderKind p) {
    const auto cli = findExecutableOnPath(p == ProviderKind::Codex ? L"codex" : p == ProviderKind::Claude ? L"claude" : L"agy");
    if (!cli.empty()) return cli;
    if (p == ProviderKind::Claude) {
        auto local = under(L"HOME", L".local/bin/claude");
        return mac::isExecutable(local) ? local : findDesktopClaude();
    }
    if (p == ProviderKind::Antigravity) {
        auto local = under(L"HOME", L".antigravity/bin/agy");
        if (mac::isExecutable(local)) return local;
    }
    const std::wstring bundled = p == ProviderKind::Codex ? L"/Applications/Codex.app/Contents/Resources/codex"
                                    : L"/Applications/Antigravity.app/Contents/Resources/app/bin/agy";
    return mac::isExecutable(bundled) ? bundled : std::wstring{};
}

bool mac::desktopManaged(const std::wstring& cli) {
    char resolved[PATH_MAX];
    if (!realpath(wideToUtf8(cli).c_str(), resolved)) return false;
    const auto path = utf8ToWide(resolved);
    auto claude = provider::under(L"HOME", L"Library/Application Support/Claude/claude-code");
    return path.starts_with(L"/Applications/Codex.app/Contents/") ||
           path.starts_with(L"/Applications/Antigravity.app/Contents/") ||
           (!claude.empty() && path.starts_with(claude + L'/'));
}

std::optional<std::string> provider::runCodexUpdate(const std::wstring& cli, const std::wstring& dir,
                                                    CancelToken stop, ULONGLONG deadline) {
    const auto prefix = parentPath(dir);
    const auto package = joinPath(prefix, L"lib/node_modules/@openai/codex/bin/codex.js");
    struct stat installed{}, npmEntry{};
    if (fileName(dir) == L"bin" && stat(wideToUtf8(cli).c_str(), &installed) == 0 &&
        stat(wideToUtf8(package).c_str(), &npmEntry) == 0 && installed.st_dev == npmEntry.st_dev &&
        installed.st_ino == npmEntry.st_ino) {
        const auto npm = findExecutableOnPath(L"npm");
        if (npm.empty()) return {};
        return runHiddenProcess(npm, ProcessMode::Update, dir, {{L"npm_config_prefix", prefix}},
                                L"install -g @openai/codex@latest", stop, deadline);
    }
    return runHiddenProcess(cli, ProcessMode::Update, dir, {}, L"update", stop, deadline);
}

bool mac::liveProcess(int64_t pid) {
    return pid > 0 && pid <= INT_MAX && (kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM);
}

bool mac::createPrivateDirectory(const std::wstring& path) {
    return mkdir(wideToUtf8(path).c_str(), 0700) == 0;
}

bool mac::hasDefaultClaudeKeychainItem() {
    @autoreleasepool {
        return SecItemCopyMatching((__bridge CFDictionaryRef)passwordQuery(@"Claude Code-credentials", false),
                                   nullptr) == errSecSuccess;
    }
}

Json mac::claudeKeychainCredentials(const std::wstring& isolatedProfile) {
    @autoreleasepool {
        if (isolatedProfile.empty()) return readService(@"Claude Code-credentials");
        // Claude scopes the service to the first eight hex digits of SHA-256(CLAUDE_CONFIG_DIR).
        const auto path = wideToUtf8(isolatedProfile);
        unsigned char digest[CC_SHA256_DIGEST_LENGTH];
        CC_SHA256(path.data(), static_cast<CC_LONG>(path.size()), digest);
        return readService([NSString stringWithFormat:@"Claude Code-credentials-%02x%02x%02x%02x",
                                                      digest[0], digest[1], digest[2], digest[3]]);
    }
}

std::string provider::agyEmail() {
    @autoreleasepool {
        return address(readService(@"gemini:antigravity")["id_token_email"]);
    }
}
} // namespace qg
