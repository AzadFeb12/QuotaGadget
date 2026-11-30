#include "Providers.h"
#include "CliUpdater.h"
#include "WinHandle.h"
#include <objbase.h>
#include <algorithm>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>

namespace {
std::wstring variable(const wchar_t* key) {
    wchar_t value[32768]{};
    const auto n = GetEnvironmentVariableW(key,value,static_cast<DWORD>(std::size(value)));
    return n && n < std::size(value) ? value : L"";
}
struct CaseLess {
    bool operator()(const std::wstring& a,const std::wstring& b) const { return _wcsicmp(a.c_str(),b.c_str()) < 0; }
};
using Environment = std::map<std::wstring,std::wstring,CaseLess>;
std::vector<wchar_t> childEnvironment(const Environment& overrides) {
    wchar_t* all = GetEnvironmentStringsW();
    if (!all) throw std::runtime_error("Environment unavailable");
    struct Free { wchar_t* p; ~Free() { FreeEnvironmentStringsW(p); } } free{all};
    Environment vars;
    for (auto p = all; *p; p += wcslen(p)+1) {
        std::wstring entry(p);
        auto split = entry.find(L'=',1);
        if (split != entry.npos) vars[entry.substr(0,split)] = entry.substr(split+1);
    }
    for (const auto& [k,v] : overrides) {
        if (v.empty()) vars.erase(k);
        else vars[k] = v;
    }
    std::vector<wchar_t> block;
    for (const auto& [k,v] : vars) {
        auto entry = k + L"=" + v;
        block.insert(block.end(),entry.begin(),entry.end());
        block.push_back(0);
    }
    block.push_back(0);
    return block;
}
struct AttributeList {
    std::vector<unsigned char> bytes;
    PPROC_THREAD_ATTRIBUTE_LIST list{};
    ~AttributeList() { if (list) DeleteProcThreadAttributeList(list); }
    bool setHandles(HANDLE (&handles)[3]) {
        SIZE_T size{};
        InitializeProcThreadAttributeList(nullptr,1,0,&size);
        bytes.resize(size);
        auto buffer = reinterpret_cast<PPROC_THREAD_ATTRIBUTE_LIST>(bytes.data());
        if (!InitializeProcThreadAttributeList(buffer,1,0,&size)) return false;
        list = buffer;
        return UpdateProcThreadAttribute(list,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,handles,sizeof(handles),nullptr,nullptr) != FALSE;
    }
};
enum class Mode { Usage, Login, Tier, Authenticate, Version, Update };
using Clock = std::chrono::steady_clock;
struct JobDrain {
    HANDLE job;
    bool updating;
    bool completed = false;
    ~JobDrain() {
        if (!updating || completed) return;
        if (!TerminateJobObject(job, 1)) return;
        const auto until = Clock::now() + std::chrono::seconds(1);
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info{};
        while (Clock::now() < until &&
               QueryInformationJobObject(job, JobObjectBasicAccountingInformation, &info, sizeof(info), nullptr) &&
               info.ActiveProcesses) Sleep(10);
    }
};
std::optional<Json> reply(std::string_view line, int id) {
    try {
        auto j = Json::parse(line);
        if (j["id"].number(-1) == id && j["method"].kind == Json::Null) {
            if (j["error"].kind != Json::Null) return Json{};
            return j["result"];
        }
    } catch (const std::exception&) {}
    return std::nullopt;
}
bool sendLine(HANDLE pipe, std::string line) {
    line.push_back('\n');
    DWORD sent{};
    // Each request fits the requested pipe capacity and follows the previous reply.
    return line.size() <= 65536 && WriteFile(pipe,line.data(),static_cast<DWORD>(line.size()),&sent,nullptr) &&
           sent == line.size();
}
std::optional<std::string> command(const fs::path& cli, Mode mode, const fs::path& cwd, Environment env,
                                   const wchar_t* arguments, std::stop_token stop, Clock::time_point deadline = {}) {
    if (cli.empty() || stop.stop_requested() || (deadline != Clock::time_point{} && Clock::now() >= deadline))
        return std::nullopt;
    const bool acp = mode == Mode::Tier || mode == Mode::Authenticate;
    const bool updating = mode == Mode::Version || mode == Mode::Update;
    auto exe = cli;
    auto cmd = L"\"" + exe.wstring() + L"\" " + arguments;
    if (_wcsicmp(cli.extension().c_str(),L".cmd") == 0) {
        wchar_t sys[MAX_PATH]{};
        if (!GetSystemDirectoryW(sys,MAX_PATH)) return std::nullopt;
        exe = fs::path(sys)/L"cmd.exe";
        env[L"QuotaGadgetCli"] = cli.wstring();
        cmd = L"\"" + exe.wstring() + L"\" /d /v:off /s /c \"\"%QuotaGadgetCli%\" " + arguments + L"\"";
    }
    auto block = childEnvironment(env);
    SECURITY_ATTRIBUTES attrs{sizeof(SECURITY_ATTRIBUTES),nullptr,TRUE};
    WinHandle in,writer,reader,out,errors(CreateFileW(L"NUL",GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,&attrs,OPEN_EXISTING,0,nullptr));
    if (errors.value == INVALID_HANDLE_VALUE || !CreatePipe(&in.value,&writer.value,&attrs,65536) ||
        !CreatePipe(&reader.value,&out.value,&attrs,65536) || !SetHandleInformation(writer.value,HANDLE_FLAG_INHERIT,0) ||
        !SetHandleInformation(reader.value,HANDLE_FLAG_INHERIT,0)) return std::nullopt;
    HANDLE inherited[]{in.value,out.value,errors.value};
    AttributeList allowed;
    if (!allowed.setHandles(inherited)) return std::nullopt;
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = in.value;
    si.StartupInfo.hStdOutput = out.value;
    si.StartupInfo.hStdError = errors.value;
    si.lpAttributeList = allowed.list;
    WinHandle job(CreateJobObjectW(nullptr,nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!job.value || !SetInformationJobObject(job.value,JobObjectExtendedLimitInformation,&limits,sizeof(limits)))
        return std::nullopt;
    PROCESS_INFORMATION pi{};
    const DWORD flags = CREATE_SUSPENDED | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT;
    if (!CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,TRUE,flags,block.data(),cwd.empty() ? nullptr : cwd.c_str(),
                        &si.StartupInfo,&pi)) return std::nullopt;
    WinHandle process(pi.hProcess), thread(pi.hThread);
    if (!AssignProcessToJobObject(job.value,process.value)) {
        TerminateProcess(process.value,1);
        return std::nullopt;
    }
    JobDrain drain{job.value, updating};
    if (ResumeThread(thread.value) == static_cast<DWORD>(-1)) return std::nullopt;
    in.close(); out.close(); errors.close();
    if (acp) {
        if (!sendLine(writer.value,R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":1,"clientCapabilities":{}}})"))
            return std::nullopt;
    } else writer.close();

    std::string buffer;
    int expected = 1;
    if (!updating) {
        const auto seconds = mode == Mode::Tier ? 15 : mode == Mode::Usage ? 90 : 600;
        deadline = Clock::now() + std::chrono::seconds(seconds);
    }
    while (!stop.stop_requested() && Clock::now() < deadline) {
        DWORD available{};
        if (!PeekNamedPipe(reader.value,nullptr,0,nullptr,&available,nullptr)) {
            if (GetLastError() != ERROR_BROKEN_PIPE) return std::nullopt;
            available = 0;
        }
        if (available) {
            char bytes[8192];
            DWORD n{};
            if (!ReadFile(reader.value,bytes,(std::min)(available,static_cast<DWORD>(sizeof(bytes))),&n,nullptr)) return std::nullopt;
            if (mode != Mode::Login && mode != Mode::Update) {
                if (buffer.size()+n > (mode == Mode::Version ? 4096u : 4u*1024*1024)) return std::nullopt;
                buffer.append(bytes,n);
            }
            if (acp) {
                size_t end;
                while ((end = buffer.find('\n')) != buffer.npos) {
                    auto result = reply(std::string_view(buffer).substr(0,end),expected);
                    buffer.erase(0,end+1);
                    if (!result) continue;
                    if (result->kind != Json::Object) return std::nullopt;
                    if (expected == 2) return result->dump();
                    std::string next;
                    if (mode == Mode::Authenticate) {
                        auto& methods = (*result)["authMethods"].items;
                        if (std::none_of(methods.begin(),methods.end(),[](const Json& m){return m["id"].text()=="oauth-personal";}))
                            return std::nullopt;
                        next = R"({"jsonrpc":"2.0","id":2,"method":"authenticate","params":{"methodId":"oauth-personal"}})";
                    } else {
                        Json msg = Json::parse(R"({"jsonrpc":"2.0","id":2,"method":"session/new"})");
                        Json params = Json::object();
                        params.set("cwd",Json::str(utf8(cwd.wstring())));
                        params.set("mcpServers",Json::array());
                        msg.set("params",std::move(params));
                        next = msg.dump();
                    }
                    if (!sendLine(writer.value,next)) return std::nullopt;
                    expected = 2;
                }
            }
            continue;
        }
        const auto wait = WaitForSingleObject(process.value,25);
        if (wait == WAIT_FAILED) return std::nullopt;
        if (wait == WAIT_OBJECT_0) {
            if (PeekNamedPipe(reader.value,nullptr,0,nullptr,&available,nullptr) && available) continue;
            DWORD code{};
            if (acp || !GetExitCodeProcess(process.value,&code) || code != 0) return std::nullopt;
            if (updating) {
                JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info{};
                if (!QueryInformationJobObject(job.value, JobObjectBasicAccountingInformation, &info, sizeof(info), nullptr))
                    return std::nullopt;
                if (info.ActiveProcesses) { Sleep(25); continue; }
                // Descendants may have written output just before their final exit.
                if (PeekNamedPipe(reader.value,nullptr,0,nullptr,&available,nullptr) && available) continue;
                drain.completed = true;
            }
            return buffer;
        }
    }
    return std::nullopt;
}
fs::path installed(const wchar_t* var, const wchar_t* relative) {
    fs::path root(variable(var));
    if (!root.is_absolute()) return {};
    std::error_code ec;
    auto path = root / relative;
    return fs::is_regular_file(path,ec) ? path : fs::path{};
}
fs::path onPath(const std::wstring& name) {
    auto dirs = variable(L"PATH");
    for (size_t pos = 0; pos < dirs.size();) {
        auto end = dirs.find(L';',pos);
        auto segment = dirs.substr(pos,end == dirs.npos ? dirs.npos : end-pos);
        if (segment.size() > 1 && segment.front() == L'"' && segment.back() == L'"') segment = segment.substr(1,segment.size()-2);
        fs::path dir(segment);
        if (dir.is_absolute()) for (auto ext : {L".exe",L".cmd"}) {
            auto path = dir/(name+ext);
            std::error_code ec;
            if (fs::is_regular_file(path,ec)) return path;
        }
        if (end == dirs.npos) break;
        pos = end+1;
    }
    return {};
}
bool desktopManaged(const fs::path& cli) {
    auto normalized = cli.lexically_normal();
    const auto& path = normalized.make_preferred().native();
    for (auto root : {fs::path(variable(L"LOCALAPPDATA")) / L"OpenAI/Codex",
                      fs::path(variable(L"APPDATA")) / L"Claude"}) {
        if (!root.is_absolute()) continue;
        root = root.lexically_normal();
        root.make_preferred();
        const auto prefix = root.native() + L'\\';
        if (path.size() > prefix.size() && CompareStringOrdinal(path.data(), static_cast<int>(prefix.size()),
            prefix.c_str(), static_cast<int>(prefix.size()), TRUE) == CSTR_EQUAL) return true;
    }
    return false;
}
std::mutex& cliGate(Provider provider) {
    static std::array<std::mutex, cliUpdate::providers.size()> gates;
    return gates[static_cast<size_t>(provider)];
}
std::unique_lock<std::mutex> waitForCli(Provider provider, std::stop_token stop) {
    std::unique_lock lock(cliGate(provider), std::defer_lock);
    while (!stop.stop_requested() && !lock.try_lock()) Sleep(25);
    return lock;
}
struct TierCache {
    std::mutex gate;
    int64_t next{};
    std::string email, tier;
    void invalidate() {
        std::scoped_lock lock(gate);
        next = 0;
        tier.clear();
    }
};
TierCache tierCache;

cliUpdate::Result updateCli(Provider provider, std::stop_token stop, bool (*busy)(Provider)) {
    using cliUpdate::Status;
    const auto cli = provider::findCli(provider);
    if (cli.empty()) return {Status::NotFound, {}, {}};
    if (desktopManaged(cli)) return {Status::DesktopManaged, {}, {}};
    std::unique_lock lock(cliGate(provider), std::try_to_lock);
    if (!lock || busy(provider)) return {Status::SkippedInUse, {}, {}};
    const auto deadline = Clock::now() + std::chrono::seconds(120);
    const auto dir = cli.parent_path();
    auto readVersion = [&] {
        const auto output = command(cli, Mode::Version, dir, {}, L"--version", stop, deadline);
        return output ? cliUpdate::parseVersion(provider, *output) : std::nullopt;
    };
    auto before = readVersion();
    if (!before) return {Status::Failed, {}, {}};
    auto updater = cli;
    const wchar_t* arguments = L"update";
    Environment env;
    std::error_code error;
    if (provider == Provider::Codex && _wcsicmp(cli.filename().c_str(), L"codex.cmd") == 0 &&
        fs::is_regular_file(dir / L"node_modules/@openai/codex/bin/codex.js", error)) {
        updater = onPath(L"npm");
        if (updater.empty()) updater = installed(L"APPDATA", L"npm/npm.cmd");
        if (updater.empty()) return {Status::Failed, std::move(*before), {}};
        arguments = L"install -g @openai/codex@latest";
        env[L"npm_config_prefix"] = dir.wstring();
    }
    if (busy(provider)) return {Status::SkippedInUse, std::move(*before), {}};
    // A failed or cancelled agy update can still have replaced the binary.
    if (provider == Provider::Antigravity) tierCache.invalidate();
    if (!command(updater, Mode::Update, dir, std::move(env), arguments, stop, deadline))
        return {Status::Failed, std::move(*before), {}};
    auto after = readVersion();
    if (!after) return {Status::Failed, std::move(*before), {}};
    const auto order = cliUpdate::compareVersions(*after, *before);
    return {order > 0 ? Status::Upgraded : order == 0 ? Status::UpToDate : Status::Failed,
        std::move(*before), std::move(*after)};
}
}

cliUpdate::Results cliUpdate::run(const Targets& targets, std::stop_token stop, bool (*busy)(Provider)) {
    Results results;
    for (size_t i = 0; i < targets.size() && !stop.stop_requested(); ++i) {
        if (!targets[i]) continue;
        try { results[i] = updateCli(providers[i], stop, busy); }
        catch (const std::exception&) { results[i].status = Status::Failed; }
    }
    return results;
}

fs::path provider::findCli(Provider p) {
    const wchar_t* name = p == Provider::Codex ? L"codex" : p == Provider::Claude ? L"claude" : L"agy";
    if (auto found = onPath(name); !found.empty()) return found;
    if (p == Provider::Antigravity) return installed(L"LOCALAPPDATA",L"agy/bin/agy.exe");
    if (p == Provider::Codex) {
        auto path = installed(L"LOCALAPPDATA",L"OpenAI/Codex/bin/codex.exe");
        return path.empty() ? installed(L"APPDATA",L"npm/codex.cmd") : path;
    }
    auto path = installed(L"USERPROFILE",L".local/bin/claude.exe");
    if (path.empty()) path = installed(L"LOCALAPPDATA",L"Programs/claude/claude.exe");
    if (!path.empty()) return path;
    fs::path roaming(variable(L"APPDATA"));
    if (!roaming.is_absolute()) return {};
    auto root = roaming/L"Claude/claude-code";
    std::error_code ec;
    fs::file_time_type latest = fs::file_time_type::min();
    for (fs::recursive_directory_iterator it(root,fs::directory_options::skip_permission_denied,ec), end; !ec && it != end; it.increment(ec)) {
        if (!safePath(it->path()) || it.depth() > 4) { it.disable_recursion_pending(); continue; }
        if (_wcsicmp(it->path().filename().c_str(),L"claude.exe") != 0) continue;
        auto time = it->last_write_time(ec);
        if (!ec && time > latest) { latest = time; path = it->path(); }
    }
    return path;
}
std::string provider::agyCommand(bool tier, std::stop_token stop) {
    const auto cli = findCli(Provider::Antigravity);
    if (!tier) return command(cli,Mode::Usage,fs::temp_directory_path(),{},L"-p /usage --output-format json --log-file NUL",stop).value_or("");
    GUID id{};
    wchar_t name[40]{};
    if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id,name,40)) return {};
    auto dir = fs::temp_directory_path()/(std::wstring(L"QuotaGadget-")+name);
    if (!fs::create_directory(dir)) return {};
    struct Cleanup { fs::path dir; ~Cleanup() { std::error_code ec; fs::remove_all(dir,ec); } } cleanup{dir};
    Environment env{{L"USERPROFILE",dir.wstring()},{L"ANTIGRAVITY_GEMINI_DIR",L""},{L"ANTIGRAVITY_APP_DATA_DIR",L""}};
    return command(cli,Mode::Tier,dir,env,L"acp --log-file NUL --include-default-customizations=false --disable-telemetry",stop).value_or("");
}
bool login(const Account& a, const fs::path& home, std::stop_token stop) {
    try {
        const auto lock = waitForCli(a.provider, stop);
        if (stop.stop_requested() || !lock) return false;
        const auto cli = provider::findCli(a.provider);
        if (cli.empty()) return false;
        if (a.provider == Provider::Antigravity) {
            if (!a.profile.empty() || !safePath(home)) return false;
            fs::create_directories(home);
            return command(cli,Mode::Authenticate,home,{},L"acp --log-file NUL",stop).has_value();
        }
        if (!ownedProfile(home,a.profile) || !safePath(a.profile)) return false;
        fs::create_directories(a.profile);
        const bool codex = a.provider == Provider::Codex;
        if (!ownedProfile(home,a.profile) || !safePath(a.profile/(codex ? L"auth.json" : L".credentials.json")) ||
            (!codex && !safePath(a.profile/L".claude.json"))) return false;
        Environment env{{codex ? L"CODEX_HOME" : L"CLAUDE_CONFIG_DIR",a.profile.wstring()}};
        return command(cli,Mode::Login,a.profile,env,codex ? L"login" : L"auth login --claudeai",stop).has_value();
    } catch (const std::exception&) { return false; }
}

Quota provider::fetchAntigravity(bool manual, std::stop_token stop, std::string (*cliEmail)(), int64_t (*epoch)()) {
    if (auto q=daemonQuota(stop)) return std::move(*q);
    if (stop.stop_requested()) return failed("Refresh cancelled");
    if (provider::findCli(Provider::Antigravity).empty()) return failed("Open Antigravity or install agy");
    const auto email = cliEmail();
    const auto usage = provider::agyCommand(false,stop);
    if (usage.empty()) { auto q = failed("Check agy login or connection"); q.email = email; return q; }
    auto q = provider::parseUsage(Provider::Antigravity,Json::parse(usage));
    q.email = email;
    if (!q.error.empty()) return q;
    auto& [gate, nextTier, cachedEmail, cachedTier] = tierCache;
    std::scoped_lock lock(gate);
    if (email != cachedEmail) { cachedEmail = email; cachedTier.clear(); nextTier = 0; }
    if (manual || epoch() >= nextTier) {
        nextTier = 0;
        try {
            auto reply = provider::agyCommand(true,stop);
            if (!reply.empty()) {
                auto session = Json::parse(reply);
                if (session.kind == Json::Object) {
                    cachedTier = provider::displayTier(session);
                    nextTier = epoch()+21600;
                }
            }
        } catch (const std::exception&) {}
    }
    q.tier = cachedTier;
    return q;
}

bool canImport(const Account& a, std::stop_token stop) {
    try {
        const auto lock = waitForCli(a.provider, stop);
        if (stop.stop_requested() || !lock) return false;
        if (a.provider!=Provider::Antigravity) return provider::hasDefaultLogin(a);
        return provider::hasDefaultLogin(a) ||
            (!provider::findCli(a.provider).empty() && !provider::agyEmail().empty());
    } catch (const std::exception&) { return false; }
}

Quota fetchQuota(const Account& a, const fs::path& home, bool manual, std::stop_token stop) {
    using provider::failed;
    if (stop.stop_requested()) return failed("Refresh cancelled");
    Quota q;
    try {
        const auto lock = waitForCli(a.provider, stop);
        if (stop.stop_requested() || !lock) return failed("Refresh cancelled");
        q = a.provider == Provider::Antigravity ? provider::fetchAntigravity(manual,stop,provider::agyEmail) :
            provider::fetchOAuth(a,home,stop);
        if (stop.stop_requested()) return failed("Refresh cancelled");
        if (!q.fetched && q.error.empty()) q.fetched = nowSeconds();
    } catch (const std::exception&) { q = failed("Check login or quota data"); }
    if (!q.error.empty() && q.email.empty() && !stop.stop_requested()) q.email = localEmail(a,home);
    return q;
}
