#include "Config.h"
#include <algorithm>
#include <climits>
#include <cmath>
#include <stdexcept>

#ifdef _WINDOWS_
#error "core must not include Win32 headers"
#endif

namespace qg {

namespace {
[[noreturn]] void bad() {
    throw std::runtime_error("Invalid gadget data");
}
std::string key(ProviderKind p) {
    switch (p) {
    case ProviderKind::Codex:
        return "codex";
    case ProviderKind::Claude:
        return "claude";
    case ProviderKind::Antigravity:
        return "antigravity";
    }
    bad();
}
const Json& member(const Json& obj, const char* a, const char* b) {
    return obj[a].kind != Json::Null ? obj[a] : obj[b];
}
AccountSpec accountFrom(const Json& j) {
    const Json& k = member(j, "provider", "Provider");
    const Json& dir = member(j, "profileDir", "ProfileDir");
    if (dir.kind != Json::String || dir.value.find('\0') != std::string::npos) bad();
    for (ProviderKind p : {ProviderKind::Codex, ProviderKind::Claude, ProviderKind::Antigravity}) {
        if (k.text() == key(p) || k.text() == providerName(p) || k.number(-1) == static_cast<int>(p))
            return {p, utf8ToWide(dir.value)};
    }
    bad();
}
std::optional<double> coordinate(const Json& value) {
    if (value.kind == Json::Number) return value.number();
    return {};
}
} // namespace

AppConfig parseConfigJson(std::string_view text) {
    AppConfig c;
    if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
    c.original = Json::parse(text);
    const auto& root = c.original;
    if (root.kind != Json::Object || (root["accounts"].kind != Json::Null && root["accounts"].kind != Json::Array))
        bad();
    for (const auto& item : root["accounts"].items) {
        auto account = accountFrom(item);
        if (std::any_of(c.rows.begin(), c.rows.end(), [&](const AccountRow& r) { return r.account == account; }))
            bad();
        c.rows.push_back({std::move(account), {}});
    }
    c.left = coordinate(root["left"]);
    c.top = coordinate(root["top"]);
    c.alwaysOnTop = root["alwaysOnTop"].flag(true);
    c.startWithWindows = root["startWithWindows"].flag();
    c.compact = root["collapsed"].flag(root["compact"].flag());
    c.hidden = root["hidden"].flag();
    c.autoUpdateClis = root["autoUpdateClis"].flag(true);
    c.lastCliUpdateUtc = parseIsoTimestamp(root["lastCliUpdateUtc"].text());
    c.cliUpdateRetryUtc = parseIsoTimestamp(root["cliUpdateRetryUtc"].text());
    const auto mask = root["cliUpdateRetryMask"].number();
    if (mask >= 1 && mask <= 7 && mask == static_cast<unsigned>(mask))
        c.cliUpdateRetryMask = static_cast<unsigned>(mask);
    auto theme = root["theme"].text();
    if (theme == "dark" || theme == "light") c.theme = theme;
    return c;
}
Json serializeConfigJson(const AppConfig& c) {
    Json root = c.original, accounts = Json::array();
    for (const AccountRow& row : c.rows) {
        Json item = Json::object();
        for (const Json& existing : c.original["accounts"].items) {
            if (accountFrom(existing) == row.account) {
                item = existing;
                break;
            }
        }
        item.set("provider", Json::str(key(row.account.provider)));
        item.set("profileDir", Json::str(wideToUtf8(row.account.profileDir)));
        accounts.items.push_back(std::move(item));
    }
    root.set("accounts", std::move(accounts));
    root.set("left", c.left ? Json::num(*c.left) : Json{});
    root.set("top", c.top ? Json::num(*c.top) : Json{});
    root.set("alwaysOnTop", Json::boolean(c.alwaysOnTop));
    root.set("startWithWindows", Json::boolean(c.startWithWindows));
    root.set("collapsed", Json::boolean(c.compact));
    if (root["compact"].kind != Json::Null) root.set("compact", Json::boolean(c.compact));
    root.set("hidden", Json::boolean(c.hidden));
    root.set("theme", Json::str(c.theme));
    root.set("autoUpdateClis", Json::boolean(c.autoUpdateClis));
    root.set("lastCliUpdateUtc", c.lastCliUpdateUtc ? Json::str(formatIsoTimestamp(c.lastCliUpdateUtc)) : Json{});
    root.set("cliUpdateRetryUtc",
             c.cliUpdateRetryUtc ? Json::str(formatIsoTimestamp(c.cliUpdateRetryUtc)) : Json{});
    root.set("cliUpdateRetryMask", Json::num(c.cliUpdateRetryMask));
    return root;
}
void applyCacheJson(std::string_view text, AppConfig& c) {
    if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
    const auto cache = Json::parse(text);
    for (const Json& entry : cache.items) {
        try {
            auto account = accountFrom(entry["Account"]);
            AccountQuota q;
            q.fetchedEpoch = parseIsoTimestamp(entry["FetchedAt"].text());
            q.tier = entry["Tier"].text();
            q.email = entry["Email"].text();
            for (auto& w : entry["Windows"].items) {
                QuotaWindow window{w["Name"].text(), w["UsedPercent"].number(-1),
                                   parseIsoTimestamp(w["ResetsAt"].text())};
                if (window.name.empty() || window.usedPercent < 0 || window.usedPercent > 100) bad();
                q.windows.push_back(std::move(window));
            }
            const auto& resets = entry["Resets"];
            double count = resets["Count"].number(-1);
            if (count >= 0 && count <= INT_MAX && std::floor(count) == count) {
                q.savedResets = static_cast<int>(count);
                for (auto& date : resets["Expiries"].items)
                    if (auto t = parseIsoTimestamp(date.text())) q.resetExpiries.push_back(t);
            }
            if (q.fetchedEpoch && !q.windows.empty()) {
                auto it = std::find_if(c.rows.begin(), c.rows.end(),
                                       [&](const AccountRow& r) { return r.account == account; });
                if (it != c.rows.end()) it->quota = std::move(q);
            }
        } catch (const std::exception&) {
            continue;
        }
    }
}
std::string serializeCacheJson(const AppConfig& c) {
    Json entries = Json::array();
    for (const auto& row : c.rows) {
        const auto& q = row.quota;
        if (!q.fetchedEpoch || q.windows.empty()) continue;
        Json entry = Json::object(), a = Json::object(), windows = Json::array();
        // The legacy cache writer uses the default enum and property naming policies.
        a.set("Provider", Json::num(static_cast<int>(row.account.provider)));
        a.set("ProfileDir", Json::str(wideToUtf8(row.account.profileDir)));
        entry.set("Account", std::move(a));
        for (auto& w : q.windows) {
            Json win = Json::object();
            win.set("Name", Json::str(w.name));
            win.set("UsedPercent", Json::num(w.usedPercent));
            win.set("ResetsAt", w.resetEpoch ? Json::str(formatIsoTimestamp(w.resetEpoch)) : Json{});
            windows.items.push_back(std::move(win));
        }
        entry.set("Windows", std::move(windows));
        entry.set("Tier", q.tier.empty() ? Json{} : Json::str(q.tier));
        entry.set("Email", q.email.empty() ? Json{} : Json::str(q.email));
        entry.set("FetchedAt", Json::str(formatIsoTimestamp(q.fetchedEpoch)));
        Json resets;
        if (q.savedResets >= 0) {
            resets = Json::object();
            Json dates = Json::array();
            for (auto t : q.resetExpiries) dates.items.push_back(Json::str(formatIsoTimestamp(t)));
            resets.set("Count", Json::num(q.savedResets));
            resets.set("Expiries", std::move(dates));
        }
        entry.set("Resets", std::move(resets));
        entries.items.push_back(std::move(entry));
    }
    return entries.dump();
}
bool isQuotaStale(const AccountQuota& q, int64_t now) {
    return !q.fetchedEpoch || now - q.fetchedEpoch > 900;
}

} // namespace qg
