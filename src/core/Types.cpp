#include "Types.h"

#include <algorithm>
#include <stdexcept>

#ifdef _WINDOWS_
#error "core must not include Win32 headers"
#endif

namespace qg {
namespace {

[[noreturn]] void invalidEncoding() {
    throw std::runtime_error("Invalid Unicode text");
}

bool separator(wchar_t ch) {
    return ch == L'\\' || ch == L'/';
}

bool equalFolded(std::wstring_view left, std::wstring_view right) {
    const auto fold = [](wchar_t ch) { return ch >= L'A' && ch <= L'Z' ? ch + (L'a' - L'A') : ch; };
    return std::ranges::equal(left, right, {}, fold, fold);
}

} // namespace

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
    if (path.size() >= 3 && path[1] == L':' && separator(path[2])) return path.substr(0, 3);
    if (path.size() >= 2 && separator(path[0]) && separator(path[1])) {
        const auto serverEnd = path.find_first_of(L"\\/", 2);
        if (serverEnd == path.npos || serverEnd == 2 || serverEnd + 1 == path.size()) return {};
        const auto shareEnd = path.find_first_of(L"\\/", serverEnd + 1);
        if (shareEnd == serverEnd + 1) return {};
        return path.substr(0, shareEnd);
    }
    return {};
}

std::wstring joinPath(std::wstring_view parent, std::wstring_view child) {
    if (parent.empty() || !pathRoot(child).empty()) return std::wstring(child);
    std::wstring result(parent);
    if (child.empty()) return result;
    if (!separator(parent.back())) result += L'\\';
    result += child;
    return result;
}

std::wstring parentPath(std::wstring_view path) {
    const auto root = pathRoot(path);
    if (!root.empty() && path.size() <= root.size()) return std::wstring(root);
    const auto split = path.find_last_of(L"\\/");
    if (split == path.npos) return {};
    return std::wstring(path.substr(0, std::max(split, root.size())));
}

std::wstring fileName(std::wstring_view path) {
    if (path == pathRoot(path)) return {};
    const auto split = path.find_last_of(L"\\/");
    return std::wstring(path.substr(split == path.npos ? 0 : split + 1));
}

std::wstring fileExtension(std::wstring_view path) {
    const auto name = fileName(path);
    const auto dot = name.find_last_of(L'.');
    return dot == name.npos || dot == 0 || name == L".." ? std::wstring{} : name.substr(dot);
}

bool AccountSpec::operator==(const AccountSpec& other) const {
    return provider == other.provider && equalFolded(profileDir, other.profileDir);
}

std::string providerName(ProviderKind provider) {
    switch (provider) {
    case ProviderKind::Codex:
        return "Codex";
    case ProviderKind::Claude:
        return "Claude";
    case ProviderKind::Antigravity:
        return "Antigravity";
    }
    throw std::runtime_error("Invalid provider");
}

std::string shortAccountLabel(const std::vector<AccountRow>& rows, size_t index) {
    const auto& row = rows.at(index);
    const auto& email = row.quota.email;
    if (email.empty()) return providerName(row.account.provider);
    const auto prefix = email.substr(0, email.find('@'));
    for (const auto& other : rows) {
        if (&other != &row &&
            equalFolded(utf8ToWide(prefix), utf8ToWide(other.quota.email.substr(0, other.quota.email.find('@')))))
            return email;
    }
    return prefix;
}

} // namespace qg
