#pragma once
#include "Json.h"
#include "Types.h"
#include <optional>

namespace qg {

struct AppConfig {
    std::vector<AccountRow> rows;
    std::optional<double> left, top;
    bool alwaysOnTop = true, launchAtStartup = false, hidden = false;
    bool compact = false;
    bool autoUpdateClis = true;
    int64_t lastCliUpdateUtc{}, cliUpdateRetryUtc{};
    unsigned cliUpdateRetryMask{};
    std::string theme = "auto";
    Json original = Json::object();
    AppConfig();
    AppConfig(AppConfig&&) noexcept;
    AppConfig& operator=(AppConfig&&) noexcept;
    ~AppConfig();
    bool hasAntigravity() const;
    std::vector<AccountRow>::iterator findAccount(const AccountSpec&);
    bool lightTheme(bool appsUseLightTheme) const {
        return theme == "light" || (theme == "auto" && appsUseLightTheme);
    }
};
AppConfig parseConfigJson(std::string_view text);
Json serializeConfigJson(const AppConfig&);
void applyCacheJson(std::string_view text, AppConfig&);
std::string serializeCacheJson(const AppConfig&);
int64_t parseIsoTimestamp(std::string_view);
std::string formatIsoTimestamp(int64_t);
bool isQuotaStale(const AccountQuota&, int64_t now);

} // namespace qg
