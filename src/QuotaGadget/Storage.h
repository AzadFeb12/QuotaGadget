#pragma once
#include "Json.h"
#include <filesystem>
#include <optional>
#include <cstdint>
namespace fs = std::filesystem;
enum class Provider { Codex, Claude, Antigravity };
enum class Skin { Card, Radial, Pill };
struct Account {
    Provider provider{};
    fs::path profile;
    bool operator==(const Account&) const;
};
struct Window { std::string name; double used{}; int64_t reset{}; };
struct Quota {
    std::vector<Window> windows;
    std::string tier, email, error;
    int resets = -1;
    std::vector<int64_t> expiries;
    int64_t fetched{};
};
struct Row { Account account; Quota quota; };
struct Config {
    std::vector<Row> rows;
    std::optional<double> left, top;
    bool alwaysOnTop=true, startWithWindows=false, hidden=false;
    Skin skin=Skin::Card, lastExpandedSkin=Skin::Card;
    std::string theme="auto";
    Json original=Json::object();
    void setSkin(Skin value) {
        skin=value;
        if (value!=Skin::Pill) lastExpandedSkin=value;
    }
    bool lightTheme(bool appsUseLightTheme) const {
        return theme=="light" || (theme=="auto" && appsUseLightTheme);
    }
};
std::wstring wide(std::string_view);
std::string utf8(std::wstring_view);
int64_t nowSeconds();
int64_t timestamp(std::string_view);
std::string isoTime(int64_t);
std::string shortLabel(const std::vector<Row>&, size_t);
std::string providerName(Provider);
fs::path defaultProfile(Provider);
bool ownedProfile(const fs::path& home,const fs::path& profile);
bool safePath(const fs::path&);
std::string readFile(const fs::path&);
void writeAtomic(const fs::path&, std::string_view);
Config loadConfig(const fs::path&);
void saveConfig(const fs::path&,Config&);
void loadCache(const fs::path&,Config&);
void saveCache(const fs::path&,const Config&);
bool stale(const Quota&,int64_t now);
