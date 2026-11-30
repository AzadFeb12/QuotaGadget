#pragma once
#include "Storage.h"

enum class Face { Expanded, Compact, Settings };
enum class Action { Surface, Refresh, Collapse, Settings, Done, Account, Detail, Remove,
    AddCodex, AddClaude, AddAntigravity, Cancel, AlwaysOnTop, StartWithWindows,
    ThemeAuto, ThemeDark, ThemeLight, Hide, Quit };

struct View {
    Face face = Face::Expanded;
    bool light = false, signingIn = false;
    std::wstring status;
    int drag = -1, slot = -1;
    float spin = 0, scroll = 0, maxHeight = 960, maxWidth = 1024;
    int64_t now = 0;
};
struct Rect {
    float x{}, y{}, w{}, h{};
    bool contains(float px, float py) const;
};
struct Hit {
    Action action = Action::Surface;
    int index = -1;
    std::wstring tip;
};
enum class Ink { Glass, Primary, Secondary, SecondaryText, Card, Track, Border, Specular, Accent, Pill,
    Mint, Amber, Coral, White, DarkTaskbar, LightTaskbar, DarkInk, LightInk };
enum class Mark { Box, Outline, Text, Meter, Codex, Claude, Antigravity, Refresh, Up, Down,
    Gear, Close, Grip, TrayDark, TrayLight, Arc };
enum class Align { Left, Center, Right };
struct Item {
    Mark mark{};
    Rect rect;
    Ink ink{};
    float radius{}, opacity = 1, size = 12, angle{};
    bool clipped{}, bold{};
    Align align{};
    std::wstring text;
    bool mono{};
    float sweep{}, fraction{};
    std::optional<uint32_t> rgb;
};
struct Region { Rect rect; Hit hit; bool clipped{}; };
struct Layout {
    float width = 286, height{}, maxScroll{}, scroll{};
    bool light{};
    float cornerRadius{};
    Rect viewport;
    std::vector<Item> items;
    std::vector<Region> regions;
    std::vector<Rect> cards;
    Hit hit(float x, float y) const;
    int dropSlot(float y) const;
    int dropDestination(int source, int slot) const;
};
Layout makeLayout(const Config&, const View&);
