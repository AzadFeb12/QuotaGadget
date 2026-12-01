#pragma once

#include "Handles.h"
#include "core/Types.h"
#include "core/Json.h"
#include <optional>

namespace qg {

using Environment = std::initializer_list<std::pair<std::wstring_view, std::wstring_view>>;
enum class ProcessMode { Usage, Login, Version, Update };

struct RpcHandshake {
    std::string_view initial;
    std::optional<std::string> (*next)(const Json& result, const std::wstring& cwd);
};

std::optional<std::string> runHiddenProcess(const std::wstring& cli, ProcessMode mode, const std::wstring& cwd,
                                            Environment env, const wchar_t* arguments, CancelToken stop,
                                            uint64_t deadline = 0, const RpcHandshake* rpc = nullptr);

bool matchesProcess(ProviderKind provider, std::wstring_view image);
bool matchesCodexNode(std::wstring_view commandLine);
bool liveProcess(int64_t pid);
bool isProviderCliInUse(ProviderKind provider);

} // namespace qg
