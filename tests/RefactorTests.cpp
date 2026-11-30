#include "core/Config.h"
#include "core/Scheduler.h"
#include "platform/FileSystem.h"
#include "ui/Layout.h"
#include "providers/ProviderCommon.h"
#include "ui/WorkerQueue.h"
#include <array>
#include <bit>
#include <cmath>
#include <stdexcept>

namespace qg::test {
namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

LPARAM receiveWorkerMessage(HWND window) {
    const auto deadline = GetTickCount64() + 5000;
    for (;;) {
        MSG message{};
        if (PeekMessageW(&message, window, WorkerQueue::finishedMessage, WorkerQueue::finishedMessage, PM_REMOVE))
            return message.lParam;
        const auto now = GetTickCount64();
        if (now >= deadline) throw std::runtime_error("Timed out waiting for typed worker");
        MsgWaitForMultipleObjects(0, nullptr, FALSE, static_cast<DWORD>(deadline - now), QS_POSTMESSAGE);
    }
}

} // namespace

void coreContracts() {
    const std::string unicode = "A\xE6\x97\xA5\xF0\x9F\x8E\xB5";
    const auto wide = utf8ToWide(unicode);
    require(wideToUtf8(wide) == unicode && wide.size() == 4, "UTF-8 and UTF-16 supplementary round trip");
    try {
        utf8ToWide("\xed\xa0\x80");
        throw std::logic_error("Accepted UTF-8 encoded surrogate");
    } catch (const std::runtime_error&) {
    }
    try {
        wideToUtf8(std::wstring(1, static_cast<wchar_t>(0xd800)));
        throw std::logic_error("Accepted unpaired UTF-16 surrogate");
    } catch (const std::runtime_error&) {
    }
    require(parentPath(L"C:\\profiles") == L"C:\\" && fileName(L"C:\\").empty() &&
                joinPath(L"C:\\profiles", L"example") == L"C:\\profiles\\example" &&
                parentPath(L"\\\\server\\share\\file") == L"\\\\server\\share" &&
                fileExtension(L"C:\\profiles\\.credentials.json") == L".json",
            "Windows path text");
    const auto raw =
        R"({"compact": true, "future": 123, "accounts": [{"provider":"antigravity","profileDir":"","extra":9}]})";
    auto config = parseConfigJson(raw);
    require(config.compact && config.rows.size() == 1 && config.autoUpdateClis, "Compatibility fixture");
    config.compact = false;
    const auto serialized = serializeConfigJson(config);
    require(!serialized["collapsed"].flag(true) && !serialized["compact"].flag(true) &&
                serialized["future"].number() == 123 &&
                serialized["accounts"].items.front()["extra"].number() == 9,
            "Mode and unknown fields persist");
    constexpr int64_t now = 200000;
    const cliUpdate::CliUpdateSchedule retry{now, now - 600, now + 900, 4};
    require(retry.due() == now + 900 && retry.targets(now).at(2) == false &&
                retry.targets(now + 900) == cliUpdate::Targets{false, false, true},
            "Only due CLI retries");
    require(formatCountdown(now + 17280, now) == L"4h48m" && formatCountdown(now, now) == L"due" &&
                remainingPercent({"5h", 12.4, now}) == 88,
            "Quota countdown and remaining percentage");

    const auto roundTrips = [](uint64_t bits) {
        const auto value = std::bit_cast<double>(bits);
        if (!std::isfinite(value)) return true;
        const auto parsed = Json::parse(Json::num(value).dump());
        return std::bit_cast<uint64_t>(parsed.number()) == bits;
    };
    require(roundTrips(0x8000000000000000) && roundTrips(1) && roundTrips(0x0010000000000000) &&
                roundTrips(0x7fefffffffffffff),
            "Signed zero and minimum and maximum finite binary64 values");
    uint64_t sample = 0x5e3ce5a814fbd39d;
    for (int i = 0; i < 2048; ++i) {
        sample = sample * 6364136223846793005ULL + 1442695040888963407ULL;
        require(roundTrips(sample), "Binary64 decimal round trip");
    }
}

void typedWorker() {
    const HWND window =
        CreateWindowExW(0, L"STATIC", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    require(window != nullptr, "Worker message window");
    struct Cleanup {
        HWND window;
        ~Cleanup() { DestroyWindow(window); }
    } cleanup{window};
    WorkerQueue queue;
    const auto home = joinPath(temporaryDirectory(), L"quota-worker-" + randomPathId());
    const AccountSpec invalid{ProviderKind::Codex, joinPath(home, L"outside")};
    queue.start(window, FetchResult{invalid, home, false, false, {}});
    require(queue.fetching() && queue.mergeRefresh(invalid, true), "Merge refresh while queued");
    auto message = queue.finish(receiveWorkerMessage(window));
    auto* result = message ? std::get_if<FetchResult>(&*message) : nullptr;
    require(result && result->repeatManual && result->quota.error == "Invalid profile" && queue.empty(),
            "Finished fetch result lands in typed variant");
    require(!queue.finish(0), "Unknown completion is ignored");

    // Hold the sign-in gate so cancellation is tested while the task is pending.
    SrwLockGuard hold(providerGate(ProviderKind::Codex));
    queue.start(window, AddAccountResult{invalid, home, true, {}, false, false, {}});
    queue.cancelSignIn();
    message = queue.finish(receiveWorkerMessage(window));
    const auto* add = message ? std::get_if<AddAccountResult>(&*message) : nullptr;
    require(add && add->cancelled && !add->success && queue.empty(),
            "Cancelling a typed sign-in wakes its worker");
}

void widgetMenuAndTooltips() {
    const auto normal = buildWidgetContextMenu(false);
    const auto compact = buildWidgetContextMenu(true);
    const std::array expectedActions{Action::Refresh, Action::ToggleCompact, Action::Settings,
                                     Action::Surface, Action::Hide,          Action::Quit};
    const std::array<std::wstring_view, 6> expectedLabels{L"Refresh", L"Compact mode", L"Settings",
                                                          L"",        L"Hide",         L"Quit"};
    for (size_t i = 0; i < normal.size(); ++i) {
        require(normal[i].action == expectedActions[i] && compact[i].action == expectedActions[i] &&
                    (normal[i].label ? std::wstring_view(normal[i].label) : L"") == expectedLabels[i] &&
                    !normal[i].checked && compact[i].checked == (i == 1),
                "Widget context menu order and checked state");
    }
    require(!normal[3].label && !compact[3].label, "Native menu separator");
    constexpr int64_t now = 1800000000;
    AccountRow codex{{ProviderKind::Codex, {}}, {}};
    codex.quota.email = "sample@example.test";
    codex.quota.tier = "Pro";
    codex.quota.savedResets = 1;
    codex.quota.fetchedEpoch = now - 901;
    codex.quota.windows = {{"5h", 14, now + 17280}, {"Week", 34, now + 597600}};
    const auto tip = formatAccountTooltip(codex, now);
    require(tip.starts_with(L"sample@example.test · Codex · Pro") && tip.find(L"5h · 86% remaining") != tip.npos &&
                tip.find(L"in 4h48m") != tip.npos && tip.find(L"7d · 66% remaining") != tip.npos &&
                tip.find(L"in 6d22h") != tip.npos && tip.find(L"Resets ") != tip.npos &&
                tip.find(L"(local)") != tip.npos && tip.find(L"1 saved reset") != tip.npos &&
                tip.find(L"Cached quota") != tip.npos,
            "Compact tooltip includes identity, remaining percentages and reset information");

    AccountRow ag{{ProviderKind::Antigravity, {}}, {}};
    ag.quota.tier = "Ultra";
    ag.quota.fetchedEpoch = now;
    ag.quota.windows = {{"Claude/GPT Week", 9, now}};
    AppConfig config;
    config.compact = true;
    config.rows = {codex, ag};
    View view;
    view.now = now;
    const auto layout = makeLayout(config, view);
    require(layout.hit(20, 20).tip == tip && layout.hit(86, 20).tip.starts_with(L"Antigravity · Ultra") &&
                layout.hit(86, 20).tip.find(L"Claude/GPT 7d · 91% remaining") != tip.npos &&
                layout.hit(86, 20).tip.ends_with(L" · due"),
            "Adjacent micro-rings expose their own full tooltip");
}

} // namespace qg::test
