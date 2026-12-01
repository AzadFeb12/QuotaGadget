#include "Types.h"
#include "Error.h"

#include <algorithm>
#include <stdexcept>

#ifdef _WINDOWS_
#error "core must not include Win32 headers"
#endif

namespace qg {
namespace {

[[noreturn]] void invalidEncoding() {
    fail("Invalid Unicode text");
}

bool separator(wchar_t ch) {
#ifdef _WIN32
    return ch == L'\\' || ch == L'/';
#else
    return ch == L'/';
#endif
}

bool equalFolded(std::wstring_view left, std::wstring_view right) {
    const auto fold = [](wchar_t ch) { return ch >= L'A' && ch <= L'Z' ? ch + (L'a' - L'A') : ch; };
    return std::ranges::equal(left, right, {}, fold, fold);
}

} // namespace

void fail(const char* message) {
    throw std::runtime_error(message);
}

void appendNumber(std::wstring& text, uint64_t value, unsigned minDigits) {
    wchar_t storage[20];
    auto end = storage + std::size(storage);
    auto write = end;
    do {
        *--write = static_cast<wchar_t>(L'0' + value % 10);
        value /= 10;
    } while (value);
    const auto digits = static_cast<unsigned>(end - write);
    if (digits < minDigits) text.append(minDigits - digits, L'0');
    text.append(write, digits);
}

std::wstring wideNumber(uint64_t value) {
    std::wstring result;
    appendNumber(result, value);
    return result;
}

std::wstring utf8ToWide(std::string_view text) {
    std::wstring result;
    result.reserve(text.size());
    size_t index = 0;
    while (index < text.size()) {
        const unsigned first = static_cast<unsigned char>(text[index++]);
        unsigned code = first;
        if (first >= 0x80) {
            if (first < 0xc2 || first > 0xf4) invalidEncoding();
            const unsigned tails = first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
            if (text.size() - index < tails) invalidEncoding();
            code = first & (0x7f >> (tails + 1));
            for (unsigned tail = 0; tail < tails; ++tail) {
                const unsigned byte = static_cast<unsigned char>(text[index++]);
                if ((byte & 0xc0) != 0x80) invalidEncoding();
                code = (code << 6) | (byte & 0x3f);
            }
            if ((tails == 2 && code < 0x800) || (tails == 3 && code < 0x10000) ||
                (code >= 0xd800 && code <= 0xdfff) || code > 0x10ffff)
                invalidEncoding();
        }
        if constexpr (sizeof(wchar_t) == 2) {
            if (code > 0xffff) {
                code -= 0x10000;
                result.push_back(static_cast<wchar_t>(0xd800 + (code >> 10)));
                code = 0xdc00 + (code & 0x3ff);
            }
        }
        result.push_back(static_cast<wchar_t>(code));
    }
    return result;
}

std::string wideToUtf8(std::wstring_view text) {
    std::string result;
    result.reserve(text.size());
    for (size_t index = 0; index < text.size(); ++index) {
        unsigned code = static_cast<unsigned>(text[index]);
        if constexpr (sizeof(wchar_t) == 2) {
            if (code >= 0xd800 && code <= 0xdbff) {
                if (++index == text.size()) invalidEncoding();
                const auto low = static_cast<unsigned>(text[index]);
                if (low < 0xdc00 || low > 0xdfff) invalidEncoding();
                code = 0x10000 + ((code - 0xd800) << 10) + low - 0xdc00;
            }
        }
        if ((code >= 0xd800 && code <= 0xdfff) || code > 0x10ffff) invalidEncoding();
        if (code < 0x80) {
            result.push_back(static_cast<char>(code));
        } else {
            unsigned tails = code < 0x800 ? 1 : code < 0x10000 ? 2 : 3;
            const unsigned lead = tails == 1 ? 0xc0 : tails == 2 ? 0xe0 : 0xf0;
            result.push_back(static_cast<char>(lead | (code >> (6 * tails))));
            while (tails) result.push_back(static_cast<char>(0x80 | ((code >> (6 * --tails)) & 0x3f)));
        }
    }
    return result;
}

std::wstring_view pathRoot(std::wstring_view path) {
#ifndef _WIN32
    return path.starts_with(L'/') ? path.substr(0, 1) : std::wstring_view{};
#else
    if (path.size() >= 3 && path[1] == L':' && separator(path[2])) return path.substr(0, 3);
    if (path.size() >= 2 && separator(path[0]) && separator(path[1])) {
        const auto serverEnd = path.find_first_of(L"\\/", 2);
        if (serverEnd == path.npos || serverEnd == 2 || serverEnd + 1 == path.size()) return {};
        const auto shareEnd = path.find_first_of(L"\\/", serverEnd + 1);
        if (shareEnd == serverEnd + 1) return {};
        return path.substr(0, shareEnd);
    }
    return {};
#endif
}

std::wstring joinPath(std::wstring_view parent, std::wstring_view child) {
    if (parent.empty() || !pathRoot(child).empty()) return std::wstring(child);
    std::wstring result(parent);
    if (child.empty()) return result;
#ifdef _WIN32
    if (!separator(parent.back())) result += L'\\';
#else
    if (!separator(parent.back())) result += L'/';
#endif
    result += child;
    return result;
}

std::wstring joinText(std::initializer_list<std::wstring_view> parts) {
    size_t length = 0;
    for (const auto text : parts) length += text.size();
    std::wstring result;
    result.reserve(length);
    for (const auto text : parts) result += text;
    return result;
}

std::wstring parentPath(std::wstring_view path) {
    const auto root = pathRoot(path);
    if (!root.empty() && path.size() <= root.size()) return std::wstring(root);
#ifdef _WIN32
    const auto split = path.find_last_of(L"\\/");
#else
    const auto split = path.rfind(L'/');
#endif
    if (split == path.npos) return {};
    return std::wstring(path.substr(0, std::max(split, root.size())));
}

std::wstring_view fileName(std::wstring_view path) {
    if (path == pathRoot(path)) return {};
#ifdef _WIN32
    const auto split = path.find_last_of(L"\\/");
#else
    const auto split = path.rfind(L'/');
#endif
    return path.substr(split == path.npos ? 0 : split + 1);
}

std::wstring_view fileExtension(std::wstring_view path) {
    const auto name = fileName(path);
    const auto dot = name.find_last_of(L'.');
    return dot == name.npos || dot == 0 || name == L".." ? std::wstring_view{} : name.substr(dot);
}

AccountSpec::AccountSpec() = default;
AccountSpec::AccountSpec(ProviderKind provider, std::wstring_view profile)
    : provider(provider), profileDir(profile) {}
AccountSpec::AccountSpec(const AccountSpec&) = default;
AccountSpec::AccountSpec(AccountSpec&&) noexcept = default;
AccountSpec& AccountSpec::operator=(const AccountSpec&) = default;
AccountSpec& AccountSpec::operator=(AccountSpec&&) noexcept = default;
AccountSpec::~AccountSpec() = default;

AccountQuota::AccountQuota() = default;
AccountQuota::AccountQuota(const AccountQuota&) = default;
AccountQuota::AccountQuota(AccountQuota&&) noexcept = default;
AccountQuota& AccountQuota::operator=(const AccountQuota&) = default;
AccountQuota& AccountQuota::operator=(AccountQuota&&) noexcept = default;
AccountQuota::~AccountQuota() = default;

QuotaWindow::QuotaWindow(std::string_view name, double usedPercent, int64_t resetEpoch)
    : name(name), usedPercent(usedPercent), resetEpoch(resetEpoch) {}
QuotaWindow::QuotaWindow(const QuotaWindow&) = default;
QuotaWindow::QuotaWindow(QuotaWindow&&) noexcept = default;
QuotaWindow& QuotaWindow::operator=(const QuotaWindow&) = default;
QuotaWindow& QuotaWindow::operator=(QuotaWindow&&) noexcept = default;
QuotaWindow::~QuotaWindow() = default;

bool AccountSpec::operator==(const AccountSpec& other) const {
#ifdef _WIN32
    return provider == other.provider && equalFolded(profileDir, other.profileDir);
#else
    return provider == other.provider && profileDir == other.profileDir;
#endif
}

std::string_view providerName(ProviderKind provider) {
    switch (provider) {
    case ProviderKind::Codex:
        return "Codex";
    case ProviderKind::Claude:
        return "Claude";
    case ProviderKind::Antigravity:
        return "Antigravity";
    }
    fail("Invalid provider");
}

QuotaPeriod quotaPeriod(std::string_view name) {
    const auto separator = name.rfind(' ');
    if (separator != name.npos) name.remove_prefix(separator + 1);
    if (name == "5h") return QuotaPeriod::FiveHour;
    if (name == "Week" || name == "Weekly" || name == "Wk" || name == "7d") return QuotaPeriod::Weekly;
    return QuotaPeriod::Other;
}

std::string_view quotaPool(std::string_view name) {
    if (name == "Gemini" || name.starts_with("Gemini ")) return "Gemini";
    if (name == "Claude" || name.starts_with("Claude ") || name == "Claude/GPT" || name.starts_with("Claude/GPT "))
        return "Claude";
    return {};
}

unsigned quotaWindowOrder(std::string_view name) {
    const auto pool = quotaPool(name);
    const unsigned base = pool == "Claude" ? 3 : (pool.empty() && name.find(' ') != name.npos ? 6 : 0);
    return base + static_cast<unsigned>(quotaPeriod(name));
}

void orderQuotaWindows(AccountQuota& quota) {
    auto& windows = quota.windows;
    for (size_t i = 1; i < windows.size(); ++i) {
        const auto order = quotaWindowOrder(windows[i].name);
        for (auto j = i; j > 0 && order < quotaWindowOrder(windows[j - 1].name); --j)
            std::swap(windows[j], windows[j - 1]);
    }
}

std::string_view shortAccountLabel(const std::vector<AccountRow>& rows, size_t index) {
    const auto& row = rows.at(index);
    const std::string_view email = row.quota.email;
    if (email.empty()) return providerName(row.account.provider);
    const auto prefix = email.substr(0, email.find('@'));
    const auto wide = utf8ToWide(prefix);
    for (const auto& other : rows) {
        const std::string_view otherEmail = other.quota.email;
        if (&other != &row && equalFolded(wide, utf8ToWide(otherEmail.substr(0, otherEmail.find('@')))))
            return email;
    }
    return prefix;
}

} // namespace qg
