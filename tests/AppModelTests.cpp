#include "ui/AppModel.h"
#include <stdexcept>

namespace qg::test {
namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

struct Fixture {
    std::wstring home = joinPath(temporaryDirectory(), L"quota-model-" + randomPathId());
    AppOptions options{joinPath(home, L"accounts.json")};
    AccountSpec local{ProviderKind::Antigravity, {}};
    AccountSpec owned{ProviderKind::Codex, joinPath(joinPath(home, L"profiles"), randomPathId())};
    Fixture() { createDirectories(home); }
    ~Fixture() { removeTemporaryTree(home); }
};

void mergeFetches() {
    Fixture f;
    AppModel model(f.options);
    check(model.insertAccountRow(f.local), "insert quota fixture");
    WorkerResult work = FetchResult{f.local, f.home, false, false, {}};
    auto& fetch = std::get<FetchResult>(work);
    check(!mergeRefresh(work, f.owned, true), "different accounts need separate refreshes");
    check(mergeRefresh(work, f.local, false) && !fetch.repeatManual, "poll joins a pending poll");
    check(mergeRefresh(work, f.local, true) && mergeRefresh(work, f.local, true) && fetch.repeatManual,
          "manual refreshes queue one follow-up for a running poll");
    fetch.quota.windows.emplace_back("5h", 42, 0);
    fetch.quota.email = "before@example.test";
    const auto effects = model.acceptWorkerResult(work, 12345);
    check(effects.manual && effects.fetch.size() == 1 && effects.fetch.front() == f.local,
          "completed poll requests the manual follow-up");
    const auto& quota = model.config.rows.at(0).quota;
    check(quota.fetchedEpoch == 12345 && quota.windows.at(0).usedPercent == 42 &&
              AppModel(f.options).config.rows.at(0).quota.email == "before@example.test",
          "successful fetch stamps and persists the quota");

    work = FetchResult{f.local, f.home, true, false, {}};
    check(mergeRefresh(work, f.local, true) && !std::get<FetchResult>(work).repeatManual,
          "a running manual fetch satisfies another manual refresh");
    auto& empty = std::get<FetchResult>(work).quota;
    empty.email = "BEFORE@example.test";
    empty.error = "temporary failure";
    check(model.acceptWorkerResult(work, 12400).fetch.empty() && quota.windows.size() == 1 &&
              quota.error == "temporary failure" && quota.fetchedEpoch == 12345,
          "failed fetch for the same identity keeps previous quota");
    empty.email = "after@example.test";
    model.acceptWorkerResult(work, 12401);
    check(quota.windows.empty() && quota.email == "after@example.test" &&
              AppModel(f.options).config.rows.at(0).quota.windows.empty(),
          "an identity change discards the previous quota from memory and cache");

    model.removeAccountRow(0);
    work = FetchResult{f.local, f.home, false, true, {}};
    std::get<FetchResult>(work).quota.windows.emplace_back("5h", 9, 0);
    check(model.acceptWorkerResult(work, 12500).fetch.empty() && model.config.rows.empty() &&
              Json::parse(readFileBytes(model.cache)).items().empty(),
          "a late fetch cannot resurrect a removed row or request another fetch");
}

void accountChanges() {
    Fixture f;
    AppModel model(f.options);
    WorkerResult discovery = DiscoverResult{{f.local, f.owned, f.local}};
    check(!mergeRefresh(discovery, f.local, true), "discovery is independent of quota refreshes");
    const auto effects = model.acceptWorkerResult(discovery, 100);
    check(effects.fetch.size() == 2 && effects.fetch[0] == f.local && effects.fetch[1] == f.owned &&
              !effects.manual && model.config.rows.size() == 2,
          "discovery persists unique rows and fetches each once");
    model.view.reorder.begin(2, 0);
    model.view.reorder.move(60, 0, 100);
    model.commitAccountReorder(101);
    check(model.config.rows.front().account == f.owned &&
              loadConfigFile(f.options.config).rows.front().account == f.owned,
          "drag completion persists the new order");

    // A directory in place of the destination reliably fails atomic replacement on both hosts.
    model.options.config = joinPath(f.home, L"blocked");
    createDirectories(model.options.config);
    model.view.reorder.begin(2, 0);
    model.view.reorder.move(60, 0, 200);
    model.commitAccountReorder(201);
    check(model.config.rows.front().account == f.owned && !model.view.reorder.dragging(),
          "failed reorder restores the original slots and releases the drag");
    model.removeAccountRow(0);
    check(model.config.rows.size() == 2 && model.config.rows.front().account == f.owned,
          "failed removal restores the row at its original slot");
    const AccountSpec another{ProviderKind::Claude, joinPath(joinPath(f.home, L"profiles"), randomPathId())};
    check(!model.insertAccountRow(another) && model.config.rows.size() == 2,
          "failed insert leaves no in-memory row");
    check(!model.toggleSetting(model.config.compact) && !model.config.compact && !model.view.status.empty(),
          "failed setting save restores the previous value and reports the failure");
    static std::vector<bool> startupRequests;
    startupRequests.clear();
    const auto setStartup = [](bool enable) {
        startupRequests.push_back(enable);
        return true;
    };
    check(!model.toggleStartup(setStartup, L"Startup failed") && !model.config.launchAtStartup &&
              startupRequests == std::vector<bool>{true, false},
          "failed startup preference save restores the native startup registration");
    model.options.config = f.options.config;
    model.removeAccountRow(1);
    check(model.toggleSetting(model.config.compact) && AppModel(f.options).config.compact &&
              loadConfigFile(f.options.config).rows.size() == 1,
          "successful removal and setting change survive a reload");
}

void signInAndCliUpdates() {
    Fixture f;
    f.options.isolated = true;
    AppModel isolated(f.options);
    check(!isolated.prepareAddAccount(ProviderKind::Codex) && !isolated.view.signingIn &&
              !isolated.prepareCliUpdate(true, 100) && !isolated.view.updatingClis,
          "isolated mode suppresses sign-in and manual updates");
    f.options.isolated = false;
    AppModel model(f.options);
    auto add = model.prepareAddAccount(ProviderKind::Antigravity);
    check(add && add->tryDefault && model.view.signingIn && !model.prepareAddAccount(ProviderKind::Claude),
          "first local sign-in reserves a single sign-in slot");
    WorkerResult work = std::move(*add);
    std::get<AddAccountResult>(work).cancelled = true;
    check(model.acceptWorkerResult(work, 100).fetch.empty() && !model.view.signingIn && model.config.rows.empty(),
          "cancelled sign-in releases its slot without inserting an account");
    auto retry = model.prepareAddAccount(ProviderKind::Antigravity);
    check(retry.has_value(), "retry local sign-in after cancellation");
    retry->success = true;
    work = std::move(*retry);
    const auto added = model.acceptWorkerResult(work, 101);
    check(!model.view.signingIn && added.fetch.size() == 1 && added.fetch[0] == f.local &&
              !model.prepareAddAccount(ProviderKind::Antigravity) && !model.view.signingIn,
          "completed local sign-in fetches once and prevents duplicate Antigravity sign-in");

    model.config.autoUpdateClis = false;
    const auto now = model.cliSchedule.fullDue;
    check(!model.prepareCliUpdate(false, now), "disabled automatic check stays idle when due");
    auto update = model.prepareCliUpdate(true, now);
    check(update && update->fullPass && update->targets == cliUpdate::all && model.view.updatingClis &&
              !model.prepareCliUpdate(true, now),
          "manual update covers every CLI and prevents overlapping checks");
    update->success = true;
    update->summary.busy[1] = true;
    update->summary.message = L"One CLI is busy";
    work = std::move(*update);
    model.acceptWorkerResult(work, now);
    const auto saved = loadConfigFile(f.options.config);
    check(!model.view.updatingClis && model.view.cliUpdateStatus == L"One CLI is busy" &&
              saved.lastCliUpdateUtc == now && saved.cliUpdateRetryMask == 2 &&
              saved.cliUpdateRetryUtc == now + cliUpdate::retryInterval,
          "completion persists successful check time and the busy provider retry");
    model.config.autoUpdateClis = true;
    check(!model.prepareCliUpdate(false, saved.cliUpdateRetryUtc - 1), "busy retry waits until its deadline");
    const auto due = model.prepareCliUpdate(false, saved.cliUpdateRetryUtc);
    check(due && !due->fullPass && due->targets == cliUpdate::Targets{false, true, false},
          "only the busy provider is checked on retry");
}
} // namespace

void appModelTests() {
    mergeFetches();
    accountChanges();
    signInAndCliUpdates();
}
} // namespace qg::test
