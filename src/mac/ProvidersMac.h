#pragma once

#include "core/Json.h"
#include "core/Types.h"

namespace qg::mac {

char lowerAscii(char c) noexcept;
bool isExecutable(const std::wstring& path);
bool desktopManaged(const std::wstring& cli);
bool liveProcess(int64_t pid);
bool createPrivateDirectory(const std::wstring& path);
bool hasDefaultClaudeKeychainItem();
Json claudeKeychainCredentials(const std::wstring& isolatedProfile);

} // namespace qg::mac
