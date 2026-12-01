#include "core/Config.h"
#include "core/Scheduler.h"
#include "platform/FileSystem.h"
#include "ui/OverlayLayout.h"
#ifdef _WIN32
#include "ui/TooltipWindow.h"
#include "providers/ProviderCommon.h"
#include "ui/WorkerQueue.h"
#else
#include "mac/RendererMac.h"
#endif
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <ctime>
#include <stdexcept>

namespace qg::test {
namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void tooltipPlacement() {
    constexpr ScreenEdges<int> work{-1000, -50, 0, 750};
    constexpr auto side = TooltipPlacement::SideWing;
    constexpr auto bar = TooltipPlacement::HorizontalBar;
    const auto check = [&](ScreenEdges<int> owner, TooltipPlacement mode, ScreenPoint<int> expected,
                           int width = 220, int height = 80) {
        for (const auto anchor : {ScreenPoint<int>{-950, 0}, ScreenPoint<int>{-50, 700}}) {
            const auto origin = placeTooltipOrigin(owner, work, anchor, width, height, 8, mode);
            require(origin.x == expected.x && origin.y == expected.y &&
                        origin.x >= work.left && origin.x + width <= work.right &&
                        origin.y >= work.top && origin.y + height <= work.bottom,
                    "fixed tooltip origin ignores the anchor and stays inside the work area");
        }
    };
    check({-210, 90, -54, 280}, side, {-438, 90});
    check({-944, 90, -788, 280}, side, {-780, 90});
    check({-760, 690, -230, 730}, side, {-998, 670}, 230);
    check({-900, 90, -110, 280}, side, {-900, 288});
    check({-890, 660, -90, 730}, side, {-310, 572});
    check({-900, 90, -720, 130}, bar, {-900, 138});
    check({-238, 90, -58, 130}, bar, {-278, 138});
    check({-238, 700, -58, 740}, bar, {-278, 612});
    check({-1040, -55, -860, -15}, bar, {-1000, -7});
    check({-238, 0, 12, 740}, bar, {-220, -50});
    const auto origin = placeTooltipOrigin({860.5, 90.0, 1000.0, 180.0}, {0, 0, 1000, 800}, {980, 115.5},
                                           220.0, 80.0, 6.0, TooltipPlacement::Pointer);
    require(origin.x == 634.5 && origin.y == 115.5, "pointer tooltip fits left of its owner at fractional coordinates");
}

void hoveredAccountRows() {
    AppConfig config;
    config.rows = {{{ProviderKind::Codex, {}}, {}},
                   {{ProviderKind::Antigravity, {}}, {}},
                   {{ProviderKind::Claude, {}}, {}}};
    config.rows[1].quota.windows = {{"Gemini Week", 0, 1000}, {"Claude/GPT Week", 0, 1000}};
    const auto isHighlight = [](const Item& item) { return item.mark == Mark::Box && item.ink == Ink::Tonal; };
    for (bool compact : {false, true}) {
        config.compact = compact;
        View view;
        const auto idle = makeLayout(config, view);
        require(std::none_of(idle.items.begin(), idle.items.end(), isHighlight), "idle rows have no hover highlight");
        for (int row = 0; row < 3; ++row) {
            view.hoveredRow = row;
            const auto hovered = makeLayout(config, view);
            require(hovered.width == idle.width && hovered.height == idle.height &&
                        hovered.items.size() == idle.items.size() + 1,
                    "hover adds a single item without resizing the gadget");
            const auto box = std::find_if(hovered.items.begin(), hovered.items.end(), isHighlight);
            require(box != hovered.items.end() && box->clipped, "hovered row draws a clipped tonal box");
            const auto& r = box->rect;
            const auto& viewport = hovered.viewport;
            const auto gauge = std::next(box);
            require(gauge != hovered.items.end() && r.contains(gauge->rect.x, gauge->rect.y) &&
                        hovered.hit(gauge->rect.x, gauge->rect.y).index == row &&
                        r.x >= viewport.x && r.y >= viewport.y && r.x + r.w <= viewport.x + viewport.w &&
                        r.y + r.h <= viewport.y + viewport.h,
                    "hover highlight is drawn before the selected gauge and fits the viewport");
            require(compact ? r.h == 32 && box->radius == 14 : r.h == (row == 1 ? 69 : 46) && box->radius == 9,
                    "hover highlight covers both quota pools in an expanded normal row");
        }
    }
}

#ifdef _WIN32
LPARAM receiveWorkerMessage(HWND window) {
    const auto deadline = steadyMillis() + 5000;
    for (;;) {
        MSG message{};
        if (PeekMessageW(&message, window, WorkerQueue::finishedMessage, WorkerQueue::finishedMessage, PM_REMOVE))
            return message.lParam;
        const auto now = steadyMillis();
        if (now >= deadline) throw std::runtime_error("Timed out waiting for typed worker");
        MsgWaitForMultipleObjects(0, nullptr, FALSE, static_cast<DWORD>(deadline - now), QS_POSTMESSAGE);
    }
}

#endif
} // namespace

void coreContracts() {
    const std::string unicode = "A\xE6\x97\xA5\xF0\x9F\x8E\xB5";
    const auto wide = utf8ToWide(unicode);
    require(wideToUtf8(wide) == unicode && wide.size() == (sizeof(wchar_t) == 2 ? 4 : 3), "UTF-8 and UTF-16 supplementary round trip");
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
#ifdef _WIN32
    require(parentPath(L"C:\\profiles") == L"C:\\" && fileName(L"C:\\").empty() &&
                joinPath(L"C:\\profiles", L"example") == L"C:\\profiles\\example" &&
                parentPath(L"\\\\server\\share\\file") == L"\\\\server\\share" &&
                fileExtension(L"C:\\profiles\\.credentials.json") == L".json",
            "Windows path text");
#else
    require(parentPath(L"/profiles") == L"/" && fileName(L"/").empty() &&
                joinPath(L"/profiles", L"example") == L"/profiles/example" && joinPath(L"/profiles", L"/tmp") == L"/tmp",
            "POSIX path text");
#endif
    const auto raw =
        R"({"compact": true, "future": 123, "accounts": [{"provider":"antigravity","profileDir":"","extra":9}]})";
    auto config = parseConfigJson(raw);
    require(config.compact && config.rows.size() == 1 && config.autoUpdateClis, "Compatibility fixture");
    config.compact = false;
    const auto serialized = serializeConfigJson(config);
    require(!serialized["collapsed"].flag(true) && !serialized["compact"].flag(true) &&
                serialized["future"].number() == 123 &&
                serialized["accounts"].items().front()["extra"].number() == 9,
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

#ifdef _WIN32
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

#endif

void widgetMenuAndTooltips() {
    tooltipPlacement();
    hoveredAccountRows();
#ifdef _WIN32
    Surface surface;
    const auto makeTooltip = [&](std::wstring_view text, float height) {
        return makeTooltipLayout(surface, text, false, 1000, height);
    };
#else
    const auto makeTooltip = [](std::wstring_view text, float height) {
        return makeMacTooltipLayout(text, false, 1000, height);
    };
#endif
    const auto measure = [](const Item&, float, void*) { return TextExtent{250.25f, 24.0f}; };
    const auto roomy = buildTooltipLayout(L"Quota tooltip", false, 1000, 200, measure, nullptr);
    const auto narrow = buildTooltipLayout(L"Quota tooltip", false, 250, 200, measure, nullptr);
    require(roomy.width == 273 && roomy.items.size() == 1 && !roomy.items.front().wrap &&
                narrow.width == 250 && narrow.items.size() == 1 && narrow.items.front().wrap,
            "Tooltip adds rounding headroom and still wraps at the work area width");
    const std::wstring cjk = L"日本語の長い表示名日本語の長い表示名日本語の長い表示名@example.test";
    const auto measured = makeTooltip(cjk, 200);
    require(measured.items.size() == 1 && measured.items.front().text == cjk && measured.items.front().wrap &&
                measured.items.front().rect.h > 18 && measured.width <= 320,
            "CJK tooltip uses measured glyph width");

    require(makeTooltip(L"Refresh", 200).width < 100,
            "single-word tooltip hugs its measured text");
    const auto normal = buildWidgetContextMenu(false);
    const auto compact = buildWidgetContextMenu(true);
    const std::array expectedActions{Action::Refresh, Action::ToggleCompact, Action::Settings,
                                     Action::Surface, Action::Hide,          Action::Quit};
    const std::array<std::wstring_view, 6> expectedLabels{L"Refresh", L"Compact mode", L"Settings",
                                                          L"",        L"Hide gadget",  L"Quit"};
    for (size_t i = 0; i < normal.size(); ++i) {
        require(normal[i].action == expectedActions[i] && compact[i].action == expectedActions[i] &&
                    (normal[i].label ? std::wstring_view(normal[i].label) : L"") == expectedLabels[i] &&
                    !normal[i].checked && compact[i].checked == (i == 1),
                "Widget context menu order and checked state");
    }
    require(!normal[3].label && !compact[3].label, "Widget menu separator");
    constexpr int64_t now = 1800000000;
    AccountRow codex{{ProviderKind::Codex, {}}, {}};
    codex.quota.email = "sample@example.test";
    codex.quota.tier = "Pro";
    codex.quota.savedResets = 1;
    codex.quota.fetchedEpoch = now - 901;
    codex.quota.windows = {{"5h", 14, now + 17280}, {"Week", 34, now + 597600}};
    const auto tip = formatAccountTooltip(codex, now);
    require(tip.starts_with(L"Codex · Pro\nsample@example.test") && tip.find(L"5h · 86%") != tip.npos &&
                tip.find(L"in 4h48m") != tip.npos && tip.find(L"Wk · 66%") != tip.npos &&
                tip.find(L"in 6d22h") != tip.npos && tip.find(L" (") != tip.npos &&
                tip.find(L"1 saved reset") != tip.npos && tip.find(L"Cached quota") != tip.npos,
            "Compact tooltip includes identity, remaining percentages and reset information");

    const auto localDecember = [](int day) {
        std::tm date{};
        date.tm_year = 126;
        date.tm_mon = 11;
        date.tm_mday = day;
        date.tm_hour = 1;
        date.tm_min = 22;
        date.tm_isdst = -1;
        return static_cast<int64_t>(std::mktime(&date));
    };
    const auto dec1 = localDecember(1), dec2 = localDecember(2);
    AccountRow earlyDate{{ProviderKind::Codex, {}}, {}};
    earlyDate.quota.fetchedEpoch = dec1;
    earlyDate.quota.windows = {{"5h", 14, dec2}};
    earlyDate.quota.savedResets = 1;
    earlyDate.quota.resetExpiries = {dec2};
    const auto earlyTip = formatAccountTooltip(earlyDate, dec1);
    require(earlyTip.find(L"(Dec 2 01:22)") != earlyTip.npos && earlyTip.ends_with(L"exp. Dec 2") &&
                earlyTip.find(L"  ") == earlyTip.npos,
            "Single-digit reset dates and expiries have no padding spaces");

    AccountRow ag{{ProviderKind::Antigravity, {}}, {}};
    ag.quota.tier = "Ultra";
    ag.quota.fetchedEpoch = now;
    ag.quota.windows = {{"Claude/GPT Week", 9, now}, {"Claude/GPT 5h", 25, now + 1800}};
    AppConfig config;
    config.compact = true;
    config.rows = {codex, ag};
    View view;
    view.now = now;
    const auto layout = makeLayout(config, view);
    require(layout.hit(20, 20).index == 0 && layout.hit(86, 20).index == 1,
            "Adjacent micro-rings expose their own accounts");
    const auto secondary = formatAccountTooltip(config.rows[layout.hit(86, 20).index], now);
    require(secondary.starts_with(L"Antigravity · Ultra") &&
                secondary.find(L"Claude 5h · 75%") < secondary.find(L"Claude Wk · 91% · due") &&
                makeTooltip(secondary, 300).width <= 320,
            "Legacy secondary pool uses consistent order and fits the tooltip");
    const auto tray = formatTraySummary({ag}, now);
    require(tray.find(L"Claude 5h 75%") < tray.find(L"Claude Wk 91%") && tray.find(L"Claude/GPT") == tray.npos,
            "tray uses canonical quota labels and order");
}

} // namespace qg::test
