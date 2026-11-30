#pragma once

#include "Handles.h"
#include "core/Types.h"
#include "core/Json.h"
#include <map>
#include <optional>

namespace qg {

struct EnvironmentKeyLess {
    bool operator()(const std::wstring& a, const std::wstring& b) const {
        return _wcsicmp(a.c_str(), b.c_str()) < 0;
    }
};
using Environment = std::map<std::wstring, std::wstring, EnvironmentKeyLess>;
enum class ProcessMode { Usage, Login, Version, Update };

struct RpcHandshake {
    std::string_view initial;
    std::optional<std::string> (*next)(const Json& result, const std::wstring& cwd);
};

std::optional<std::string> runHiddenProcess(const std::wstring& cli, ProcessMode mode, const std::wstring& cwd,
                                            Environment env, const wchar_t* arguments, CancelToken stop,
                                            ULONGLONG deadline = 0, const RpcHandshake* rpc = nullptr);

bool matchesProcess(ProviderKind provider, std::wstring_view image);
bool matchesCodexNode(std::wstring_view commandLine);
bool isProviderCliInUse(ProviderKind provider);

} // namespace qg
