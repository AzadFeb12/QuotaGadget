#include "CliUpdater.h"
#include "WinHandle.h"
#include <algorithm>
#include <tlhelp32.h>
#include <winternl.h>

namespace {
using namespace cliUpdate;

bool digit(char c) { return c >= '0' && c <= '9'; }
bool numeric(std::string_view id) { return !id.empty() && std::all_of(id.begin(), id.end(), digit); }
bool validNumber(std::string_view id) { return numeric(id) && (id.size() == 1 || id.front() != '0'); }
std::string_view take(std::string_view& rest, char separator) {
    const auto end = rest.find(separator);
    const auto head = rest.substr(0, end);
    rest = end == rest.npos ? std::string_view{} : rest.substr(end + 1);
    return head;
}
bool validList(std::string_view ids, bool prerelease) {
    if (ids.empty() || ids.back() == '.') return false;
    while (!ids.empty()) {
        const auto id = take(ids, '.');
        if (id.empty() || !std::all_of(id.begin(), id.end(), [](char c) {
            return digit(c) || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-';
        })) return false;
        if (prerelease && numeric(id) && !validNumber(id)) return false;
    }
    return true;
}
bool validVersion(std::string_view version) {
    const bool hasMetadata = version.find('+') != version.npos;
    const auto coreAndPre = take(version, '+');
    if (hasMetadata && !validList(version, false)) return false;
    auto prerelease = coreAndPre;
    auto core = take(prerelease, '-');
    if (core.size() != coreAndPre.size() && !validList(prerelease, true)) return false;
    return validNumber(take(core, '.')) && validNumber(take(core, '.')) && validNumber(core);
}
int numberOrder(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
    return a.compare(b);
}
bool equal(std::wstring_view a, std::wstring_view b) {
    return a.size() == b.size() && CompareStringOrdinal(a.data(), static_cast<int>(a.size()),
        b.data(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}
bool codexNode(DWORD pid) {
    WinHandle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!process.value) return GetLastError() != ERROR_INVALID_PARAMETER; // The process may have just exited.
    using Query = NTSTATUS (NTAPI*)(HANDLE, PROCESSINFOCLASS, PVOID, ULONG, PULONG);
    const auto module = GetModuleHandleW(L"ntdll.dll");
#pragma warning(suppress: 4191) // The documented GetProcAddress pattern uses this NT function's signature.
    const auto query = reinterpret_cast<Query>(module ? GetProcAddress(module, "NtQueryInformationProcess") : nullptr);
    if (!query) return true;
    constexpr auto info = static_cast<PROCESSINFOCLASS>(60); // ProcessCommandLineInformation
    std::vector<unsigned char> buffer(2048);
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
    if (offset > buffer.size() || line.Length > buffer.size() - offset || line.Length % sizeof(wchar_t)) return true;
    return matchesCodexNode(std::wstring_view(line.Buffer, line.Length / sizeof(wchar_t)));
}
const wchar_t* name(Provider provider) {
    if (provider == Provider::Codex) return L"Codex";
    return provider == Provider::Claude ? L"Claude" : L"agy";
}
}

namespace cliUpdate {
std::optional<std::string> parseVersion(Provider provider, std::string_view output) {
    constexpr std::string_view prefix = "codex-cli ", suffix = " (Claude Code)", space = " \t\r";
    while (!output.empty()) {
        auto line = take(output, '\n');
        const auto start = line.find_first_not_of(space);
        if (start == line.npos) continue;
        line = line.substr(start, line.find_last_not_of(space) - start + 1);
        if (provider == Provider::Codex && line.starts_with(prefix)) line.remove_prefix(prefix.size());
        if (provider == Provider::Claude && line.ends_with(suffix)) line.remove_suffix(suffix.size());
        if (validVersion(line)) return std::string(line);
    }
    return std::nullopt;
}

int compareVersions(std::string_view a, std::string_view b) {
    a = take(a, '+');
    b = take(b, '+');
    auto aCore = take(a, '-');
    auto bCore = take(b, '-');
    while (!aCore.empty()) {
        if (const int order = numberOrder(take(aCore, '.'), take(bCore, '.'))) return order;
    }
    if (a.empty() || b.empty()) return static_cast<int>(a.empty()) - static_cast<int>(b.empty());
    while (!a.empty() && !b.empty()) {
        const auto left = take(a, '.'), right = take(b, '.');
        const bool leftNumeric = numeric(left), rightNumeric = numeric(right);
        if (leftNumeric != rightNumeric) return leftNumeric ? -1 : 1;
        if (const int order = leftNumeric ? numberOrder(left, right) : left.compare(right)) return order;
    }
    return static_cast<int>(b.empty()) - static_cast<int>(a.empty());
}

bool matchesProcess(Provider provider, std::wstring_view image) {
    if (provider == Provider::Claude) return equal(image, L"claude.exe");
    if (provider == Provider::Antigravity) return equal(image, L"agy.exe");
    constexpr std::wstring_view prefix = L"codex-", suffix = L"-pc-windows-msvc.exe";
    return equal(image, L"codex.exe") || (image.size() > prefix.size() + suffix.size() &&
        equal(image.substr(0, prefix.size()), prefix) && equal(image.substr(image.size() - suffix.size()), suffix));
}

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
        if (after == command.size() || std::wstring_view(L" \"\t").find(command[after]) != command.npos) return true;
    }
    return false;
}

bool isInUse(Provider provider) {
    WinHandle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (snapshot.value == INVALID_HANDLE_VALUE) return true;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL present = Process32FirstW(snapshot.value, &entry); present; present = Process32NextW(snapshot.value, &entry)) {
        if (matchesProcess(provider, entry.szExeFile) ||
            (provider == Provider::Codex && equal(entry.szExeFile, L"node.exe") && codexNode(entry.th32ProcessID))) return true;
    }
    return GetLastError() != ERROR_NO_MORE_FILES;
}

Summary summarize(const Results& results) {
    Summary summary;
    std::wstring skipped, upgrade;
    int updated = 0, current = 0, failed = 0;
    bool desktop = false;
    for (size_t i = 0; i < results.size(); ++i) {
        const auto& result = results[i];
        switch (result.status) {
        case Status::Upgraded:
            ++updated;
            upgrade = std::wstring(name(providers[i])) + L" " + wide(result.before) + L" → " + wide(result.after);
            break;
        case Status::UpToDate: ++current; break;
        case Status::SkippedInUse:
            summary.busy[i] = true;
            if (!skipped.empty()) skipped += L", ";
            skipped += name(providers[i]);
            break;
        case Status::DesktopManaged: desktop = true; break;
        case Status::Failed: ++failed; break;
        case Status::NotFound: break;
        }
    }
    auto append = [&](std::wstring part) {
        if (!summary.message.empty()) summary.message += L" · ";
        summary.message += part;
    };
    if (updated) append(L"Updated " + (updated == 1 ? upgrade : std::to_wstring(updated) + L" CLIs"));
    if (!skipped.empty()) append((summary.message.empty() ? L"Skipped " : L"skipped ") + skipped + L" (in use)");
    if (failed) append((summary.message.empty() ? L"Failed " : L"failed ") + std::to_wstring(failed));
    if (current && (!skipped.empty() || failed)) append(std::to_wstring(current) + L" up to date");
    if (summary.message.empty()) summary.message = current ? L"CLIs up to date" :
        desktop ? L"Desktop apps manage these CLIs" : L"No CLIs found";
    summary.allInUse = !skipped.empty() && !updated && !current && !failed;
    return summary;
}

Schedule::Schedule(int64_t now, int64_t last, int64_t retry, unsigned mask)
    : fullDue(!last || last > now || now - last >= interval ? now + startupDelay : last + interval),
      retryDue(retry > 0 && mask ? std::clamp(retry, now + 1, now + retryInterval) : 0) {
    if (retryDue) for (size_t i = 0; i < pending.size(); ++i) pending[i] = (mask & (1u << i)) != 0;
}
int64_t Schedule::due() const { return retryDue ? std::min(fullDue, retryDue) : fullDue; }
Targets Schedule::targets(int64_t now) const {
    if (now >= fullDue) return all;
    return retryDue && now >= retryDue ? pending : Targets{};
}
unsigned Schedule::retryMask() const {
    unsigned mask{};
    for (size_t i = 0; i < pending.size(); ++i) if (pending[i]) mask |= 1u << i;
    return mask;
}
void Schedule::complete(int64_t now, bool fullPass, const Summary& summary) {
    if (fullPass) fullDue = now + interval;
    pending = summary.busy;
    retryDue = std::any_of(pending.begin(), pending.end(), [](bool busy) { return busy; }) ? now + retryInterval : 0;
}
}
