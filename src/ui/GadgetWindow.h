#pragma once
#include "HoverBarWindow.h"
#include "PopupMenuWindow.h"
#include "WorkerQueue.h"
#include "SettingsController.h"
#include "platform/FileSystem.h"
#include "platform/System.h"

namespace qg {

class GadgetWindow {
public:
    explicit GadgetWindow(AppOptions);
    int show(HINSTANCE);

private:
    friend class SettingsController;
    static constexpr UINT trayEvent = WM_APP + 2;
    static constexpr UINT initialRefresh = WM_APP + 3;
    static constexpr UINT_PTR pollTimer = 1;
    static constexpr UINT_PTR clockTimer = 2;
    static constexpr UINT_PTR spinTimer = 3;
    static constexpr UINT_PTR reorderTimer = 4;
    static constexpr UINT_PTR cliTimer = 5;
    static constexpr UINT_PTR hoverTimer = 6;

    AppOptions options;
    std::wstring home;
    std::wstring cache;
    AppConfig config;
    cliUpdate::CliUpdateSchedule cliSchedule;
    HWND hwnd{};
    UINT taskbar = RegisterWindowMessageW(L"TaskbarCreated");
    TrayIcon tray;
    bool lightTray = false;
    bool closing = false;
    bool firstLaunch = false;
    View view;
    Layout layout;
    Surface surface;
    TooltipWindow tooltip;
    HoverBarWindow hoverBar{tooltip};
    PopupMenuWindow menu;
    SettingsController settings{*this};
    Hit pressed;
    POINT start{};
    RECT atPress{};
    bool captured = false;
    bool moved = false;
    bool animating = false;
    bool hoverCheckPending = false;
    float grabOffset = 0;
    UINT dpi = 96;
    WorkerQueue jobs;

    bool save();
    bool cached();
    std::vector<AccountRow>::iterator find(const AccountSpec&);
    bool contains(const AccountSpec&);
    int pixels(float dip) const;
    float dips(int px) const;
    Hit hit(LPARAM) const;
    void arrange(bool transition = false);
    void theme();
    void updateTray();
    void visibility(bool);
    void trayMenu();
    void widgetMenu(POINT screenPoint);
    void close();
    void clearTip();
    void setHoveredRow(int row);
    void hover(LPARAM, const Hit&);
    void activate(const Hit&);
    bool showsHoverControls() const;
    void updateHoverBar();
    void hideHoverBar();
    void cancelHoverCheck();
    void hoverBarLeave();
    HWND hoverWindow() const;
    bool movable(Action) const;
    void mouseMove(LPARAM);
    void mouseUp(LPARAM);
    void releasePointer();
    void fetch(const AccountSpec&, bool manual);
    void refresh(bool manual);
    void scheduleClis();
    void updateClis(bool manual);
    void insert(const AccountSpec&);
    void done(LPARAM);
    void accept(FetchResult&);
    void accept(AddAccountResult&);
    void accept(DiscoverResult&);
    void accept(CliUpdateTaskResult&);
    LRESULT message(UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM) noexcept;
};

} // namespace qg
