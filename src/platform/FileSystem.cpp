#include "FileSystem.h"
#include "Handles.h"
#include <objbase.h>
#include <chrono>
#include <stdexcept>

namespace qg {
namespace {
[[noreturn]] void invalidPath() {
    throw std::runtime_error("Invalid gadget data or path");
}

bool missing(DWORD error) {
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

bool equalPath(const std::wstring& left, const std::wstring& right) {
    return CompareStringOrdinal(left.c_str(), -1, right.c_str(), -1, TRUE) == CSTR_EQUAL;
}

std::wstring protectedHome(const wchar_t* key, std::wstring_view child) {
    const auto root = environment(key);
    if (pathRoot(root).empty()) invalidPath();
    return joinPath(root, child);
}
} // namespace

std::wstring environment(const wchar_t* key) {
    const auto required = GetEnvironmentVariableW(key, nullptr, 0);
    if (!required) return {};
    std::wstring result(required, L'\0');
    const auto written = GetEnvironmentVariableW(key, result.data(), required);
    if (!written || written >= required) return {};
    result.resize(written);
    return result;
}

std::wstring temporaryDirectory() {
    wchar_t path[32768];
    const auto length = GetTempPathW(static_cast<DWORD>(std::size(path)), path);
    if (!length || length >= std::size(path)) invalidPath();
    return std::wstring(path, length);
}

std::wstring randomPathId() {
    GUID id{};
    wchar_t text[40]{};
    if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, text, 40)) invalidPath();
    std::wstring result;
    for (const auto ch : std::wstring_view(text))
        if (ch != L'{' && ch != L'}' && ch != L'-') result += ch;
    return result;
}

bool fileExists(const std::wstring& path) {
    const auto attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

bool directoryExists(const std::wstring& path) {
    const auto attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY);
}

void createDirectories(const std::wstring& path) {
    if (directoryExists(path)) return;
    const auto parent = parentPath(path);
    if (parent.empty() || parent == path) invalidPath();
    createDirectories(parent);
    if (!CreateDirectoryW(path.c_str(), nullptr) && !directoryExists(path)) invalidPath();
}

std::wstring normalizeFullPath(const std::wstring& path) {
    if (path.empty() || path.find(L'\0') != path.npos) invalidPath();
    const auto needed = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    if (!needed) invalidPath();
    std::wstring result(needed, L'\0');
    const auto written = GetFullPathNameW(path.c_str(), needed, result.data(), nullptr);
    if (!written || written >= needed) invalidPath();
    result.resize(written);
    return result;
}

bool isSafeIsolatedPath(const std::wstring& path) {
    if (pathRoot(path).empty() || path.find(L'\0') != path.npos || path.starts_with(L"\\\\?\\") ||
        path.starts_with(L"\\\\.\\"))
        return false;
    for (auto current = path;; current = parentPath(current)) {
        const auto name = fileName(current);
        if (name == L".." || name == L"." || (!name.empty() && (name.back() == L' ' || name.back() == L'.')) ||
            name.find(L':') != name.npos)
            return false;
        const auto attrs = GetFileAttributesW(current.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES) {
            if (!missing(GetLastError())) return false;
        } else if (attrs & FILE_ATTRIBUTE_REPARSE_POINT)
            return false;
        if (current == pathRoot(current)) return true;
    }
}

bool ownedProfilePath(const std::wstring& home, const std::wstring& profile) {
    const auto leaf = fileName(profile);
    return leaf.size() == 32 && leaf.find_first_not_of(L"0123456789abcdefABCDEF") == leaf.npos &&
           equalPath(parentPath(profile), joinPath(home, L"profiles")) && isSafeIsolatedPath(profile);
}

std::wstring defaultProfileDir(ProviderKind provider) {
    if (provider == ProviderKind::Antigravity) return {};
    return protectedHome(L"USERPROFILE", provider == ProviderKind::Codex ? L".codex" : L".claude");
}

bool isDefaultProfile(const AccountSpec& account) {
    return equalPath(account.profileDir, defaultProfileDir(account.provider));
}

std::wstring gadgetHomeDir() {
    return protectedHome(L"APPDATA", L"QuotaGadget");
}

std::vector<DirectoryEntry> listDirectory(const std::wstring& directory) {
    WIN32_FIND_DATAW data{};
    FindHandle search(FindFirstFileW(joinPath(directory, L"*").c_str(), &data));
    std::vector<DirectoryEntry> entries;
    if (!search) return entries;
    do {
        std::wstring_view name(data.cFileName);
        if (name == L"." || name == L"..") continue;
        const auto time =
            (uint64_t(data.ftLastWriteTime.dwHighDateTime) << 32) | data.ftLastWriteTime.dwLowDateTime;
        entries.push_back({std::wstring(name), time, (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0,
                           (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0});
    } while (FindNextFileW(search.value, &data));
    return entries;
}

void removeTemporaryTree(const std::wstring& directory) noexcept {
    try {
        for (const auto& entry : listDirectory(directory)) {
            const auto child = joinPath(directory, entry.name);
            if (entry.directory) {
                if (entry.reparsePoint)
                    RemoveDirectoryW(child.c_str());
                else
                    removeTemporaryTree(child);
            } else
                DeleteFileW(child.c_str());
        }
        RemoveDirectoryW(directory.c_str());
    } catch (...) {
    }
}

uint64_t fileSize(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) invalidPath();
    return (uint64_t(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
}

std::string readFileBytes(const std::wstring& path) {
    KernelHandle file(CreateFileW(path.c_str(), GENERIC_READ,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                  FILE_ATTRIBUTE_NORMAL, nullptr));
    LARGE_INTEGER size{};
    if (!file || !GetFileSizeEx(file.value, &size) || size.QuadPart > 32 * 1024 * 1024 || size.QuadPart < 0)
        invalidPath();
    std::string bytes(static_cast<size_t>(size.QuadPart), '\0');
    DWORD done{};
    if (!ReadFile(file.value, bytes.data(), static_cast<DWORD>(bytes.size()), &done, nullptr) ||
        done != bytes.size())
        invalidPath();
    return bytes;
}

void writeFileAtomic(const std::wstring& path, std::string_view data) {
    if (!isSafeIsolatedPath(path) || data.size() > MAXDWORD) invalidPath();
    createDirectories(parentPath(path));
    const auto temp = path + randomPathId() + L".tmp";
    KernelHandle file(
        CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file) invalidPath();
    DWORD done{};
    const bool written = WriteFile(file.value, data.data(), static_cast<DWORD>(data.size()), &done, nullptr) &&
                         done == data.size() && FlushFileBuffers(file.value);
    file.close();
    if (written && isSafeIsolatedPath(path) &&
        MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return;
    DeleteFileW(temp.c_str());
    invalidPath();
}

AppConfig loadConfigFile(const std::wstring& path) {
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        if (!missing(GetLastError())) invalidPath();
        return {};
    }
    auto config = parseConfigJson(readFileBytes(path));
    const auto home = parentPath(path);
    for (const auto& row : config.rows) {
        const auto& account = row.account;
        if (account.provider == ProviderKind::Antigravity
                ? !account.profileDir.empty()
                : !isDefaultProfile(account) && !ownedProfilePath(home, account.profileDir))
            invalidPath();
    }
    return config;
}

void saveConfigFile(const std::wstring& path, AppConfig& config) {
    auto original = serializeConfigJson(config);
    writeFileAtomic(path, original.dump());
    config.original = std::move(original);
}

void loadCacheFile(const std::wstring& path, AppConfig& config) {
    try {
        applyCacheJson(readFileBytes(path), config);
    } catch (const std::exception&) {
    }
}

void saveCacheFile(const std::wstring& path, const AppConfig& config) {
    writeFileAtomic(path, serializeCacheJson(config));
}

int64_t nowEpochSeconds() {
    using namespace std::chrono;
    return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
}

AppOptions parseAppOptions(int argc, wchar_t* argv[]) {
    AppOptions options;
    for (int i = 1; i < argc; ++i) {
        const std::wstring_view arg = argv[i];
        if (arg == L"--isolated")
            options.isolated = true;
        else if (arg == L"--no-tray")
            options.noTray = true;
        else if (arg == L"--startup")
            options.startup = true;
        else if (arg == L"--config" && i + 1 < argc)
            options.config = normalizeFullPath(argv[++i]);
        else if (arg == L"--render-previews" && i + 1 < argc)
            options.previews = normalizeFullPath(argv[++i]);
        else
            throw std::runtime_error("Invalid arguments");
    }
    if (options.isolated == options.config.empty() || (options.noTray && !options.isolated))
        throw std::runtime_error("Isolated mode requires a config path");
    if (!options.previews.empty()) return options;
    if (options.isolated) {
        const std::wstring protectedDirs[]{gadgetHomeDir(), defaultProfileDir(ProviderKind::Codex),
                                           defaultProfileDir(ProviderKind::Claude)};
        if (!isSafeIsolatedPath(options.config) ||
            !isSafeIsolatedPath(joinPath(parentPath(options.config), L"cache.json")))
            throw std::runtime_error("Choose an isolated folder");
        for (auto path = options.config;; path = parentPath(path)) {
            for (const auto& dir : protectedDirs)
                if (equalPath(path, dir)) throw std::runtime_error("Choose an isolated folder");
            if (path == pathRoot(path)) break;
        }
        if (equalPath(fileName(options.config), L"cache.json"))
            throw std::runtime_error("Choose a distinct config file");
    } else
        options.config = joinPath(gadgetHomeDir(), L"accounts.json");
    return options;
}

} // namespace qg
