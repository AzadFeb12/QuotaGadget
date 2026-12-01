#include "platform/FileSystem.h"
#include "platform/Handles.h"
#ifdef _WIN32
#include <objbase.h>
#include <winioctl.h>
#endif
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <future>

namespace qg::test {

namespace fs = std::filesystem;

void macPlatformTests();
void macProviderTests();
void macPresentationTests();
void oauthTests();
void desktopHistoryTests();
void antigravityTests();
void providerLoginTests();
void layoutTests();
void radialLayoutTests();
void reorderTests();
void cliVersionTests();
void cliProcessTests();
void cliScheduleTests();
void cliUpdateCommandTests();
void cliSettingsTests();
void providerParserTests();
void windowChrome();
void coreContracts();
void appModelTests();
void typedWorker();
void widgetMenuAndTooltips();
void popupMenuLayout();
void popupMenuNavigation();
namespace {
void check(bool condition, const char* failure) {
    if (!condition) throw std::runtime_error(failure);
}
template <class F> void rejects(F operation, const char* failure) {
    try {
        operation();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error(failure);
}
struct Fixture {
    fs::path root, profile;
    std::wstring config;
    Fixture() {
#ifdef _WIN32
        GUID id{};
        wchar_t buffer[40]{};
        check(SUCCEEDED(CoCreateGuid(&id)) && StringFromGUID2(id, buffer, 40), "fixture id");
        root = fs::absolute(fs::temp_directory_path()) / (std::wstring(L"quota-test-") + buffer);
#else
        root = fs::canonical(fs::temp_directory_path()) / wideToUtf8(randomPathId());
#endif
        check(fs::create_directory(root), "create fixture");
        config = (root / L"accounts.json").wstring();
        profile = root / L"profiles" / L"0123456789abcdef0123456789abcdef";
    }
    ~Fixture() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
};
void makeJunction(const fs::path& link, const fs::path& target) {
#ifdef _WIN32
    // Mount-point records contain a native target followed by an empty display name.
    struct MountPoint {
        DWORD tag;
        USHORT length, reserved, substituteOffset, substituteLength, printOffset, printLength;
        wchar_t path[1024];
    } record{};
    const auto native = L"\\??\\" + target.native();
    check(native.size() + 2 <= std::size(record.path), "junction target fits fixture");
    record.tag = IO_REPARSE_TAG_MOUNT_POINT;
    record.substituteLength = static_cast<USHORT>(native.size() * sizeof(wchar_t));
    record.printOffset = static_cast<USHORT>(record.substituteLength + sizeof(wchar_t));
    record.length = static_cast<USHORT>(8 + record.printOffset + sizeof(wchar_t));
    std::copy(native.begin(), native.end(), record.path);
    check(fs::create_directory(link), "create junction directory");
    KernelHandle dir(CreateFileW(link.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                 FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    check(dir.value != INVALID_HANDLE_VALUE, "open junction directory");
    DWORD returned{};
    check(DeviceIoControl(dir.value, FSCTL_SET_REPARSE_POINT, &record, 8u + record.length, nullptr, 0, &returned,
                          nullptr) != FALSE,
          "set junction reparse point");
#else
    fs::create_directory_symlink(target, link);
#endif
}
void jsonRoundTrip() {
    auto doc = Json::parse(R"({"values":[null,true,false,-7.50e+21,"\u0000\n\uD83D\uDCAB"],"a":[]})");
    auto encoded = doc.dump();
    check(doc["values"].items()[4].value == std::string("\0\n\xf0\x9f\x92\xab", 6), "JSON escape decoding");
    check(doc["values"].items()[3].value == "-7.50e+21", "unknown number precision");
    check(Json::parse(encoded).dump() == encoded, "DOM round trip");
}
void invalidJson() {
    for (auto* bad : {"01", "1.", "-.5", "1E", "null true", "[1,]", "{\"a\":1,}", "\"\\udc00\"", "\"\\ud800!\"",
                      "\"\xc0\x80\"", "\"\xed\xa0\x80\""})
        rejects([&] { Json::parse(bad); }, "accepted malformed JSON");
    rejects([] { Json::parse(std::string(200, '[') + "null" + std::string(200, ']')); }, "depth limit");
}
void configRoundTrip() {
    Fixture f;
    Json legacy = Json::parse(
        R"({"accounts":[],"autoUpdateClis":true,"lastCliUpdateUtc":"2030-01-12T05:12:01Z","left":-28.25,"future":{"x":[0,1e900,"🎵"]}})");
#ifdef _WIN32
    constexpr auto startup = "startWithWindows", foreignStartup = "launchAtLogin";
#else
    constexpr auto startup = "launchAtLogin", foreignStartup = "startWithWindows";
#endif
    legacy.setFlag(startup, true);
    legacy.setString(foreignStartup, "untouched");
    Json a = Json::object();
    a.set("provider", Json::str("codex"));
    a.set("profileDir", Json::str(wideToUtf8(f.profile.wstring())));
    a.set("futureId", Json::str("keep"));
    Json accounts = Json::array();
    accounts.push(a);
    accounts.push(Json::parse(R"({"provider":"antigravity","profileDir":""})"));
    legacy.set("accounts", std::move(accounts));
    writeFileAtomic(f.config, legacy.dump());
    AppConfig c = loadConfigFile(f.config);
    check(c.launchAtStartup, "read this platform's startup preference");
    c.launchAtStartup = false;
    check(c.theme == "auto" && c.alwaysOnTop && !c.hidden && c.left == -28.25 && !c.top, "legacy defaults");
    std::reverse(c.rows.begin(), c.rows.end());
    c.theme = "light";
    c.compact = true;
    saveConfigFile(f.config, c);
    auto saved = Json::parse(readFileBytes(f.config));
    check(!saved[startup].flag(true) && saved[foreignStartup].text() == "untouched",
          "persist startup preference while preserving the other platform's key");
    check(saved["future"].dump() == legacy["future"].dump() && saved["autoUpdateClis"].flag() &&
              saved["lastCliUpdateUtc"].value == legacy["lastCliUpdateUtc"].value,
          "preserve unknown settings");
    check(saved["accounts"].items()[1]["futureId"].text() == "keep" &&
              loadConfigFile(f.config).rows[0].account.provider == ProviderKind::Antigravity,
          "nested data follows reordered account");
    check(loadConfigFile(f.config).compact && loadConfigFile(f.config).theme == "light", "saved view preferences");
    for (auto theme : {"auto", "dark", "light", "unknown"}) {
        saved.set("theme", Json::str(theme));
        writeFileAtomic(f.config, saved.dump());
        const auto config = loadConfigFile(f.config);
        check(config.theme == (std::string_view(theme) == "unknown" ? "auto" : theme),
              "persist and normalize theme choices");
    }
}
void compactCompatibility() {
    Fixture f;
    struct Example {
        const char* document;
        bool compact;
    };
    for (const auto& example :
         {Example{R"({})", false}, Example{R"({"collapsed":true})", true},
          Example{R"({"skin":"card","collapsed":true})", true},
          Example{R"({"skin":"radial","collapsed":true})", true},
          Example{R"({"skin":"radial","collapsed":false})", false}, Example{R"({"skin":"radial"})", false},
          Example{R"({"skin":null,"collapsed":true})", true},
          Example{R"({"skin":{"future":["keep"]},"collapsed":"true"})", false}}) {
        auto fixture = Json::parse(example.document);
        fixture.set("future", Json::parse(R"({"layout":["keep",42]})"));
        fixture.set("accounts", Json::parse(R"([{"provider":"antigravity","profileDir":"","futureId":"keep"}])"));
        writeFileAtomic(f.config, fixture.dump());
        AppConfig c = loadConfigFile(f.config);
        check(c.compact == example.compact && c.rows.size() == 1 &&
                  c.rows.front().account.provider == ProviderKind::Antigravity,
              "load the mode and account independently of the legacy skin value");
        saveConfigFile(f.config, c);
        const auto saved = Json::parse(readFileBytes(f.config));
        check(saved["collapsed"].kind == Json::Boolean && saved["collapsed"].flag() == example.compact,
              "save the compact preference as a collapsed boolean");
        const auto hasLegacyKey = [](const Json& json) { return json.contains("skin"); };
        check(hasLegacyKey(saved) == hasLegacyKey(fixture) && saved["skin"].dump() == fixture["skin"].dump() &&
                  saved["future"].dump() == fixture["future"].dump() &&
                  saved["accounts"].dump() == fixture["accounts"].dump(),
              "mode save preserves accounts and unknown fields without creating a legacy key");
        check(loadConfigFile(f.config).compact == example.compact, "reload the saved mode");
    }
}
void invalidProfile() {
    Fixture f;
    check(ownedProfilePath(f.root.wstring(), f.profile.wstring()), "fresh owned profile");
    check(!ownedProfilePath(f.root.wstring(), (f.root / L"unrelated" / f.profile.filename()).wstring()), "reject external directory");
    check(!ownedProfilePath(f.root.wstring(), (f.root / L"profiles" / L"default").wstring()), "reject non-GUID directory");
    auto dir = f.root / L"profiles";
    fs::create_directory(dir);
    auto external = f.root / L"external";
    fs::create_directory(external);
    {
        makeJunction(f.profile, external);
        struct JunctionCleanup {
            const fs::path& link;
            ~JunctionCleanup() { std::error_code ignored; fs::remove(link, ignored); }
        } junction{f.profile};
        check(fs::equivalent(f.profile, external), "fixture junction resolves to its synthetic target");
        check(!ownedProfilePath(f.root.wstring(), f.profile.wstring()) && !isSafeIsolatedPath((f.profile / L"auth.json").wstring()),
              "refuse linked ancestor");
        Json a = Json::object();
        a.set("provider", Json::str("codex"));
        a.set("profileDir", Json::str(wideToUtf8(f.profile.wstring())));
        Json accounts = Json::array();
        accounts.push(std::move(a));
        Json config = Json::object();
        config.set("accounts", std::move(accounts));
        writeFileAtomic(f.config, config.dump());
        rejects([&] { loadConfigFile(f.config); }, "reject reparse-point account in config");
    }
    writeFileAtomic(f.config, R"({"accounts":[{"provider":"antigravity","profileDir":"unexpected"}]})");
    rejects([&] { loadConfigFile(f.config); }, "refuse malformed local provider path");
    writeFileAtomic(
        f.config,
        R"({"accounts":[{"provider":"antigravity","profileDir":""},{"provider":"antigravity","profileDir":""}]})");
    rejects([&] { loadConfigFile(f.config); }, "reject duplicate local provider");
}
void cacheCompatibility() {
    Fixture f;
    auto path = (f.root / L"cache.json").wstring();
    AppConfig c;
    c.rows.push_back({{ProviderKind::Antigravity, {}}, {}});
    writeFileAtomic(
        path,
        R"([{"Account":{"Provider":2,"ProfileDir":""},"Windows":[{"Name":"Gemini Week","UsedPercent":40.5,"ResetsAt":"2030-01-02T01:00:00.1234567+01:00"}],"Tier":"Ultra","Email":"demo@example.com","FetchedAt":"2030-01-01T00:00:00Z","Resets":{"Count":1,"Expiries":["2030-01-21T00:00:00Z"]}}])");
    loadCacheFile(path, c);
    const auto& q = c.rows[0].quota;
    check(q.tier == "Ultra" && q.fetchedEpoch == 1893456000 && q.windows.size() == 1 &&
              q.windows[0].resetEpoch == 1893542400 && q.resetExpiries.size() == 1 && q.savedResets == 1,
          "read legacy cache");
    check(!isQuotaStale(q, q.fetchedEpoch + 900) && isQuotaStale(q, q.fetchedEpoch + 901),
          "fifteen minute freshness");
    saveCacheFile(path, c);
    auto written = Json::parse(readFileBytes(path));
    check(written.items()[0]["Account"]["Provider"].number(-1) == 2 &&
              written.items()[0]["Account"]["ProfileDir"].kind == Json::String,
          "legacy cache write shape");
    const auto& entry = written.items()[0];
    check(entry["Tier"].text() == "Ultra" && entry["Email"].text() == "demo@example.com" &&
              entry["FetchedAt"].text() == "2030-01-01T00:00:00Z" &&
              entry["Windows"].items()[0]["UsedPercent"].number() == 40.5 &&
              entry["Windows"].items()[0]["ResetsAt"].text() == "2030-01-02T00:00:00Z" &&
              entry["Resets"]["Count"].number() == 1 &&
              entry["Resets"]["Expiries"].items()[0].text() == "2030-01-21T00:00:00Z",
          "legacy cache value round trip");
    written.items()[0].set("Account", Json::parse(R"({"provider":"antigravity","profileDir":""})"));
    writeFileAtomic(path, written.dump());
    c.rows[0].quota = {};
    loadCacheFile(path, c);
    check(c.rows[0].quota.email == "demo@example.com", "read camel-case cache account");
    c.rows.clear();
    saveCacheFile(path, c);
    check(Json::parse(readFileBytes(path)).items().empty(), "evict deleted accounts");
}
void atomicWrite() {
    Fixture f;
    writeFileAtomic(f.config, "previous");
    {
#ifdef _WIN32
        KernelHandle lock(CreateFileW(f.config.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                      FILE_ATTRIBUTE_NORMAL, nullptr));
        check(lock.value != INVALID_HANDLE_VALUE, "fixture lock");
        rejects([&] { writeFileAtomic(f.config, "overwrite"); }, "replacement must honor sharing");
#else
        auto link = f.root / "linked.json";
        fs::create_symlink(f.config, link);
        rejects([&] { writeFileAtomic(link.wstring(), "overwrite"); }, "replacement must reject a symlink");
        fs::remove(link);
#endif
    }
    check(readFileBytes(f.config) == "previous", "failed replace kept old data");
    check(std::distance(fs::directory_iterator(f.root), fs::directory_iterator{}) == 1, "clean failed temporary");
    const std::string first(64000, 'a'), second(64000, 'b');
    for (int iteration = 0; iteration < 32; ++iteration) {
        std::promise<void> ready, start;
        auto workerReady = ready.get_future();
        auto startWriting = start.get_future();
        auto another = std::async(std::launch::async, [&] {
            ready.set_value();
            startWriting.wait();
            writeFileAtomic(f.config, first);
        });
        workerReady.wait();
        start.set_value();
        writeFileAtomic(f.config, second);
        another.get();
        const auto data = readFileBytes(f.config);
        check(data == first || data == second, "concurrent writes keep one complete result");
    }
    check(std::distance(fs::directory_iterator(f.root), fs::directory_iterator{}) == 1,
          "concurrent writes leave no temporary files");
}
void timestampsAndLabels() {
    check(formatIsoTimestamp(parseIsoTimestamp("2030-01-01T01:01:45.123+01:00")) == "2030-01-01T00:01:45Z",
          "offset timestamp");
    check(parseIsoTimestamp("2030-02-30T10:00:00Z") == 0 && parseIsoTimestamp("2030-02-01T10:00:00+2:00") == 0,
          "reject invalid time");
    AppConfig c;
    AccountRow first{{ProviderKind::Codex, {}}, {}};
    first.quota.email = "Studio@example.com";
    c.rows.push_back(first);
    check(shortAccountLabel(c.rows, 0) == "Studio", "unique local-part label");
    AccountRow second{{ProviderKind::Claude, {}}, {}};
    second.quota.email = "studio@work.dev";
    c.rows.push_back(second);
    check(shortAccountLabel(c.rows, 0) == "Studio@example.com" &&
              shortAccountLabel(c.rows, 1) == "studio@work.dev",
          "ambiguous local parts");
}
void themePreference() {
    AppConfig c;
    check(c.lightTheme(true) && !c.lightTheme(false), "Auto follows app theme");
    c.theme = "dark";
    check(!c.lightTheme(true), "Dark overrides light system");
    c.theme = "light";
    check(c.lightTheme(false), "Light overrides dark system");
}
} // namespace
int runAll() {
    struct Case {
        const char* name;
        void (*run)();
    };
    const Case cases[] = {{"JSON round trip", jsonRoundTrip},
                          {"malformed JSON", invalidJson},
                          {"settings compatibility", configRoundTrip},
                          {"profile validation", invalidProfile},
                          {"cache compatibility", cacheCompatibility},
                          {"atomic persistence", atomicWrite},
                          {"display data", timestampsAndLabels},
                          {"theme preference", themePreference},
                          {"compact compatibility", compactCompatibility},
                          {"layout and hit testing", layoutTests},
#ifdef _WIN32
                          {"frameless DWM popup", qg::test::windowChrome},
#endif
                          {"provider parsers", qg::test::providerParserTests},
#ifdef _WIN32
                          {"owned-only OAuth refresh", oauthTests},
                          {"Claude Desktop fallback", desktopHistoryTests},
                          {"Antigravity daemon and CLI fallback", antigravityTests},
                          {"isolated provider login", providerLoginTests},
#endif
                          {"radial layout", radialLayoutTests},
                          {"animated Settings reorder", reorderTests},
                          {"CLI version precedence", cliVersionTests},
#ifdef _WIN32
                          {"CLI process matching", cliProcessTests},
#endif
                          {"CLI update cadence", cliScheduleTests},
#ifdef _WIN32
                          {"hidden CLI update commands and cancellation", cliUpdateCommandTests},
#endif
                          {"CLI update settings", cliSettingsTests},
                          {"portable core contracts", qg::test::coreContracts},
                          {"shared application model", appModelTests},
                          {"widget context menu and account tooltips", qg::test::widgetMenuAndTooltips},
#ifdef _WIN32
                          {"typed worker execution and cancellation", qg::test::typedWorker},
                          {"popup menu model and layout", popupMenuLayout},
                          {"popup menu placement and keyboard navigation", popupMenuNavigation},
#else
                          {"macOS platform", macPlatformTests},
                          {"macOS providers", macProviderTests},
                          {"macOS presentation", macPresentationTests},
#endif
    };
    int failed = 0;
    for (const auto& test : cases) {
        try {
            test.run();
            std::printf("PASS %s\n", test.name);
        } catch (const std::exception& e) {
            std::printf("FAIL %s (%s)\n", test.name, e.what());
            ++failed;
        }
    }
    std::printf("%zu test groups, %d failed\n", std::size(cases), failed);
    return failed ? 1 : 0;
}

} // namespace qg::test
