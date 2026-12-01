#include "providers/ProviderCommon.h"
#include "platform/Process.h"
#include <CommonCrypto/CommonDigest.h>
#import <Foundation/Foundation.h>
#import <Security/Security.h>
#include <climits>
#include <cstdlib>
#include <sys/stat.h>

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

std::wstring provider::findExecutableOnPath(const std::wstring& name) {
    const auto paths = cliSearchPath();
    std::wstring_view remaining(paths);
    while (!remaining.empty()) {
        const auto colon = remaining.find(L':');
        const auto dir = remaining.substr(0, colon);
        if (dir.starts_with(L"/")) {
            auto candidate = joinPath(dir, name);
            if (isExecutable(candidate)) return candidate;
        }
        if (colon == remaining.npos) break;
        remaining.remove_prefix(colon + 1);
    }
    return {};
}

std::wstring provider::findProviderCli(ProviderKind p) {
    const auto name = p == ProviderKind::Codex ? L"codex" : p == ProviderKind::Claude ? L"claude" : L"agy";
    const auto cli = findExecutableOnPath(name);
    if (!cli.empty()) return cli;
    if (p == ProviderKind::Claude) {
        auto local = under(L"HOME", L".local/bin/claude");
        return isExecutable(local) ? local : findDesktopClaude();
    }
    if (p == ProviderKind::Antigravity) {
        auto local = under(L"HOME", L".antigravity/bin/agy");
        if (isExecutable(local)) return local;
    }
    const std::wstring bundled = p == ProviderKind::Codex ? L"/Applications/Codex.app/Contents/Resources/codex"
                                       : L"/Applications/Antigravity.app/Contents/Resources/app/bin/agy";
    return isExecutable(bundled) ? bundled : std::wstring{};
}

bool provider::desktopManaged(const std::wstring& cli) {
    char resolved[PATH_MAX];
    if (!realpath(wideToUtf8(cli).c_str(), resolved)) return false;
    const auto path = utf8ToWide(resolved);
    auto claude = provider::under(L"HOME", L"Library/Application Support/Claude/claude-code");
    return path.find(L".app/Contents/") != path.npos ||
           (!claude.empty() && path.starts_with(claude + L'/'));
}

std::optional<std::string> provider::runCodexUpdate(const std::wstring& cli, const std::wstring& dir,
                                                    CancelToken stop, uint64_t deadline) {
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

bool provider::hasDefaultClaudeKeychainItem() {
    @autoreleasepool {
        return SecItemCopyMatching((__bridge CFDictionaryRef)passwordQuery(@"Claude Code-credentials", false),
                                   nullptr) == errSecSuccess;
    }
}

Json provider::claudeKeychainCredentials(const std::wstring& isolatedProfile) {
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
