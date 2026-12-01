#include "Process.h"
#ifdef _WIN32
#include <tlhelp32.h>
#include <winternl.h>
#endif

namespace qg {

#ifdef _WIN32
namespace {
bool equal(std::wstring_view a, std::wstring_view b) {
    return a.size() == b.size() && CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(),
                                                        static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}
bool codexNode(DWORD pid) {
    KernelHandle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!process.value) return GetLastError() != ERROR_INVALID_PARAMETER; // The process may have just exited.
    wchar_t image[MAX_PATH];
    DWORD size = MAX_PATH;
    if (QueryFullProcessImageNameW(process.value, 0, image, &size) &&
        !equal(fileName(std::wstring_view(image, size)), L"node.exe"))
        return false;
    using Query = NTSTATUS(NTAPI*)(HANDLE, PROCESSINFOCLASS, PVOID, ULONG, PULONG);
    const auto module = GetModuleHandleW(L"ntdll.dll");
#pragma warning(suppress : 4191) // The documented GetProcAddress pattern uses this NT function's signature.
    const auto query =
        reinterpret_cast<Query>(module ? GetProcAddress(module, "NtQueryInformationProcess") : nullptr);
    if (!query) return true;
    constexpr auto info = static_cast<PROCESSINFOCLASS>(60); // ProcessCommandLineInformation
    std::string buffer(2048, '\0');
    ULONG required{};
    auto status = query(process.value, info, buffer.data(), static_cast<ULONG>(buffer.size()), &required);
    if (status != 0 && required > buffer.size() && required <= 65536 + sizeof(UNICODE_STRING)) {
        buffer.resize(required);
        status = query(process.value, info, buffer.data(), required, &required);
    }
    if (status != 0) return true;
    const auto& line = *reinterpret_cast<const UNICODE_STRING*>(buffer.data());
    if (!line.Length) return false;
    const auto offset = reinterpret_cast<uintptr_t>(line.Buffer) - reinterpret_cast<uintptr_t>(buffer.data());
    if (offset > buffer.size() || line.Length > buffer.size() - offset || line.Length % sizeof(wchar_t))
        return true;
    return matchesCodexNode(std::wstring_view(line.Buffer, line.Length / sizeof(wchar_t)));
}
} // namespace

bool matchesProcess(ProviderKind provider, std::wstring_view image) {
    if (provider == ProviderKind::Claude) return equal(image, L"claude.exe");
    if (provider == ProviderKind::Antigravity) return equal(image, L"agy.exe");
    constexpr std::wstring_view prefix = L"codex-", suffix = L"-pc-windows-msvc.exe";
    return equal(image, L"codex.exe") ||
           (image.size() > prefix.size() + suffix.size() && equal(image.substr(0, prefix.size()), prefix) &&
            equal(image.substr(image.size() - suffix.size()), suffix));
}

#endif

bool matchesCodexNode(std::wstring_view commandLine) {
    std::wstring command(commandLine);
    for (auto& c : command) {
        if (c >= L'A' && c <= L'Z') c += L'a' - L'A';
        if (c == L'\\') c = L'/';
    }
    if (command.find(L"@openai/codex") != command.npos) return true;
    for (size_t pos = command.find(L"codex"); pos != command.npos; pos = command.find(L"codex", pos + 1)) {
        if (pos && std::wstring_view(L"/ \"\t").find(command[pos - 1]) == command.npos) continue;
        size_t after = pos + 5;
        if (command.compare(after, 3, L".js") == 0) after += 3;
        if (after == command.size() || std::wstring_view(L" \"\t").find(command[after]) != command.npos)
            return true;
    }
    return false;
}

#ifdef _WIN32
bool isProviderCliInUse(ProviderKind provider) {
    KernelHandle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (snapshot.value == INVALID_HANDLE_VALUE) return true;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL present = Process32FirstW(snapshot.value, &entry); present;
         present = Process32NextW(snapshot.value, &entry)) {
        if (matchesProcess(provider, entry.szExeFile) ||
            (provider == ProviderKind::Codex && equal(entry.szExeFile, L"node.exe") &&
             codexNode(entry.th32ProcessID)))
            return true;
    }
    return GetLastError() != ERROR_NO_MORE_FILES;
}
#endif

} // namespace qg
