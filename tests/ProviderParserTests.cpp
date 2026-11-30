#include "ProviderFixtures.h"

namespace qg::test {
namespace {
std::string syntheticJwt(const char* plan) {
    auto json = Json::parse(R"({"email":"quota@example.com","https://api.openai.com/auth":{}})");
    auto claims = Json::object();
    claims.set("chatgpt_plan_type", Json::str(plan));
    json.set("https://api.openai.com/auth", std::move(claims));
    constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string token = "x.";
    unsigned buffer = 0, bits = 0;
    for (unsigned char byte : json.dump()) {
        buffer = (buffer << 8) | byte;
        bits += 8;
        while (bits >= 6) {
            bits -= 6;
            token += alphabet[(buffer >> bits) & 63];
        }
    }
    if (bits) token += alphabet[(buffer << (6 - bits)) & 63];
    return token + ".y";
}

} // namespace

void providerParserTests() {
    auto c = provider::parseUsage(ProviderKind::Codex, Json::parse(R"({
        "rate_limit":{"primary_window":{"used_percent":0,"limit_window_seconds":18000,"reset_at":2000000000},
                      "secondary_window":{"used_percent":100,"limit_window_seconds":604800}},
        "rate_limit_reset_credits":{"available_count":2}})"));
    check(c.windows.size() == 2 && c.windows[0].resetEpoch == 2000000000 && c.windows[0].name == "5h" &&
              c.windows[1].name == "Week" && c.windows[0].usedPercent == 0 && c.windows[1].usedPercent == 100 &&
              c.savedResets == 2,
          "Codex quota windows and credits");
    for (const auto& [plan, label] : {std::pair{"pro", "Pro"},
                                      {"prolite", "Pro Lite"},
                                      {"plus", "Plus"},
                                      {"free", "Free"},
                                      {"team", "Team"},
                                      {"business", "Business"},
                                      {"enterprise", "Enterprise"},
                                      {"unrecognized", ""}}) {
        Json auth = Json::object(), tokens = Json::object();
        tokens.set("id_token", Json::str(syntheticJwt(plan)));
        auth.set("tokens", std::move(tokens));
        provider::readIdentity(ProviderKind::Codex, auth, {}, c);
        check(c.email == "quota@example.com" && c.tier == label, "Codex JWT identity and tier");
    }
    const auto bad = provider::parseUsage(
        ProviderKind::Codex, Json::parse(R"({"rate_limit":{"primary_window":{"used_percent":101}}})"));
    check(bad.windows.empty() && !bad.error.empty(), "invalid utilization");
    auto claude = provider::parseUsage(
        ProviderKind::Claude,
        Json::parse(R"({"five_hour":{"utilization":55,"resets_at":"2030-01-01T02:00:00+02:00"},
        "seven_day":{"utilization":100,"resets_at":"2030-01-02T00:00:00Z"}})"));
    check(claude.windows.size() == 2 && claude.windows[0].name == "5h" &&
              claude.windows[0].resetEpoch == 1893456000 && claude.windows[0].usedPercent == 55 &&
              claude.windows[1].name == "Week" && claude.windows[1].usedPercent == 100 &&
              claude.windows[1].resetEpoch == 1893542400,
          "Claude utilization and expiry");
    check(provider::parseUsage(ProviderKind::Claude, Json::parse(R"({"five_hour":{"utilization":55},
        "seven_day":{"utilization":-1}})"))
                  .windows.size() == 1,
          "discard invalid weekly utilization");
    auto claudeAuth =
        Json::parse(R"({"claudeAiOauth":{"subscriptionType":"max","rateLimitTier":"default_claude_max_20x"}})");
    const auto metadata = Json::parse(R"({"oauthAccount":{"emailAddress":"work@work.dev"}})");
    provider::readIdentity(ProviderKind::Claude, claudeAuth, metadata, claude);
    check(claude.email == "work@work.dev" && claude.tier == "Max 20×", "Claude Max 20× metadata");
    auto five =
        Json::parse(R"({"claudeAiOauth":{"subscriptionType":"max","rateLimitTier":"default_claude_max_5x"}})");
    provider::readIdentity(ProviderKind::Claude, five, metadata, claude);
    check(claude.tier == "Max 5×", "Claude Max 5× metadata");
    auto ag = provider::parseUsage(ProviderKind::Antigravity,
                                   Json::parse(R"({"status":"SUCCESS","command":{"name":"usage","data":{"groups":[
        {"name":"Gemini Models","buckets":[{"window":"weekly","remaining_fraction":0.125},{"window":"5h","enabled":false,"remaining_fraction":0}]}
    ]}}})"));
    check(ag.windows.size() == 1 && ag.windows[0].name == "Gemini Week" && ag.windows[0].usedPercent == 87.5,
          "agy grouped quotas");
    const auto legacy =
        provider::parseDaemon({}, Json::parse(R"({"userStatus":{"cascadeModelConfigData":{"clientModelConfigs":[
        {"label":"Gemini Pro","quotaInfo":{"remainingFraction":0.75}},
        {"label":"Gemini Argon","quotaInfo":{"remainingFraction":0}},
        {"label":"Claude Sonnet","quotaInfo":{"remainingFraction":0.5}},
        {"label":"GPT","quotaInfo":{"remainingFraction":0.2}},
        {"label":"Claude Disabled","disabled":true,"quotaInfo":{"remainingFraction":0}}]}}})"));
    check(legacy.windows.size() == 2 && legacy.windows[0].name == "Gemini" &&
              legacy.windows[0].usedPercent == 25 && legacy.windows[1].name == "Claude/GPT" &&
              legacy.windows[1].usedPercent == 80,
          "legacy daemon model pools");
    const auto paid = provider::parseDaemon({}, Json::parse(R"({"userStatus":{
        "planStatus":{"planInfo":{"planName":"Pro"}},
        "userTier":{"id":"g1-ultra-tier","name":"Google AI Ultra"}}})"));
    check(paid.tier == "Ultra", "daemon subscription tier takes precedence over the base plan");
    const auto named = provider::parseDaemon({}, Json::parse(R"json({"userStatus":{
        "planStatus":{"planInfo":{"planName":"Pro"}},"userTier":{"name":"Google AI Ultra (5x)"}}})json"));
    check(named.tier == "Ultra 5×", "daemon subscription tier name uses ACP formatting");
    auto hist = Json::parse(
        R"({"version":2,"samples":[{"t":9000000,"org":"test","u":{"sd":65}},{"t":8000000,"org":"test","u":{"sd":42}}]})");
    auto desktop = provider::historySample(hist, 9001);
    check(desktop.windows.size() == 1 && desktop.windows[0].usedPercent == 65 && desktop.fetchedEpoch == 9000,
          "latest desktop history");
    check(provider::historySample(hist, 16200).error.empty() &&
              provider::historySample(hist, 16201).error == "Open Claude Desktop to refresh",
          "two-hour desktop history boundary");
    hist.set("version", Json::num(1));
    check(provider::historySample(hist, 9001).windows.size() == 1, "legacy desktop history v1");
    hist.set("version", Json::num(3));
    check(provider::historySample(hist, 9001).windows.empty(), "unsupported desktop history");
    check(provider::displayTier(
              Json::parse(R"({"_meta":{"antigravity":{"tier":{"id":"g1-ultra-lite-tier"}}}})")) == "Ultra Lite",
          "ACP tier");
}

} // namespace qg::test
