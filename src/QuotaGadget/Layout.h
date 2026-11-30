#pragma once
#include "Storage.h"
#include "Reorder.h"

enum class Face { Gadget, Settings };
enum class Action { Surface, Refresh, Settings, Done, Account, Detail, Remove,
    AddCodex, AddClaude, AddAntigravity, Cancel, AlwaysOnTop, StartWithWindows,
    SkinCard, SkinRadial, ThemeAuto, ThemeDark, ThemeLight, Hide, Quit };

struct View {
    Face face = Face::Gadget;
    bool light = false, signingIn = false, hovered = false;
    std::wstring status;
    Reorder reorder;
    float spin = 0, scroll = 0, maxHeight = 960;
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
enum class Ink { Glass, Primary, Secondary, SecondaryText, Track, Divider, Elevated, Accent, Tonal,
    Mint, Amber, Coral, White, DarkTaskbar, LightTaskbar, DarkInk, LightInk };
enum class Mark { Box, Shadow, Text, Meter, Codex, Claude, Antigravity, Refresh,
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
    float cornerRadius = 16;
    Rect viewport;
    std::vector<Item> items;
    std::vector<Region> regions;
    std::vector<Rect> cards;
    Hit hit(float x, float y) const;
    std::optional<Skin> skinOnDoubleClick(float x, float y, Skin skin, Face face) const;
};
Layout makeLayout(const Config&, const View&);
