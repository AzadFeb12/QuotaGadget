#pragma once

#include "core/Config.h"

namespace qg {

bool fileExists(const std::wstring& path);
bool directoryExists(const std::wstring& path);
void createDirectories(const std::wstring& path);
std::wstring normalizeFullPath(const std::wstring& path);
bool isSafeIsolatedPath(const std::wstring& path);
bool ownedProfilePath(const std::wstring& home, const std::wstring& profile);
std::wstring defaultProfileDir(ProviderKind provider);
bool isDefaultProfile(const AccountSpec&);
std::wstring gadgetHomeDir();
std::wstring environment(const wchar_t* key);
std::wstring temporaryDirectory();
std::wstring randomPathId();
uint64_t fileSize(const std::wstring& path);
std::string readFileBytes(const std::wstring& path);
void writeFileAtomic(const std::wstring&, std::string_view);

struct DirectoryEntry {
    std::wstring name;
    uint64_t modified{};
    bool directory{};
    bool reparsePoint{};
};
std::vector<DirectoryEntry> listDirectory(const std::wstring& directory);
void removeTemporaryTree(const std::wstring& directory) noexcept;

AppConfig loadConfigFile(const std::wstring&);
void saveConfigFile(const std::wstring&, AppConfig&);
void loadCacheFile(const std::wstring&, AppConfig&);
void saveCacheFile(const std::wstring&, const AppConfig&);
int64_t nowEpochSeconds();

struct AppOptions {
    std::wstring config;
    std::wstring previews;
    bool isolated = false;
    bool noTray = false;
    bool startup = false;
};
AppOptions parseAppOptions(int argc, wchar_t* argv[]);

} // namespace qg
