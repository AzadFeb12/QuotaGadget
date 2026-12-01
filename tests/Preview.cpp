#include "Preview.h"
#include "ui/HoverBarWindow.h"
#include "ui/PopupMenuWindow.h"
#include "ui/RenderGraphics.h"
#include "platform/FileSystem.h"
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <ctime>

namespace qg {

using Microsoft::WRL::ComPtr;

namespace {
ComPtr<IWICImagingFactory> imaging() {
    ComPtr<IWICImagingFactory> wic;
    check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)));
    return wic;
}
void writePng(IWICImagingFactory* wic, IWICBitmap* bitmap, const std::wstring& path) {
    ComPtr<IWICStream> stream;
    check(wic->CreateStream(&stream));
    check(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE));
    ComPtr<IWICBitmapEncoder> encoder;
    check(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder));
    check(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache));
    ComPtr<IWICBitmapFrameEncode> frame;
    check(encoder->CreateNewFrame(&frame, nullptr));
    check(frame->Initialize(nullptr));
    UINT w = 0, h = 0;
    check(bitmap->GetSize(&w, &h));
    check(frame->SetSize(w, h));
    check(frame->SetResolution(192, 192));
    auto format = GUID_WICPixelFormat32bppBGRA;
    check(frame->SetPixelFormat(&format));
    check(frame->WriteSource(bitmap, nullptr));
    check(frame->Commit());
    check(encoder->Commit());
}
void savePreviewPng(Renderer& renderer, const Layout& layout, const std::wstring& path,
                    const Layout* popup = nullptr, D2D1_POINT_2F offset = {}) {
    auto wic = imaging();
    ComPtr<ID2D1Factory> d2d;
    check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.GetAddressOf()));
    ComPtr<IWICBitmap> bitmap;
    const float x = std::min(0.0f, offset.x), y = std::min(0.0f, offset.y);
    const float width = std::max(layout.width, popup ? offset.x + popup->width : 0) - x;
    const float height = std::max(layout.height, popup ? offset.y + popup->height : 0) - y;
    check(wic->CreateBitmap(static_cast<UINT>(std::ceil(width * 2)), static_cast<UINT>(std::ceil(height * 2)),
                            GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap));
    check(bitmap->SetResolution(192, 192));
    ComPtr<ID2D1RenderTarget> target;
    check(d2d->CreateWicBitmapRenderTarget(
        bitmap.Get(),
        D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                                     D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
                                     192, 192),
        &target));
    target->BeginDraw();
    target->Clear(D2D1::ColorF(0, 0));
    // Composite the glass over a neutral desktop while keeping the corners transparent.
    ComPtr<ID2D1SolidColorBrush> backdrop;
    check(target->CreateSolidColorBrush(
        paletteColor(layout.light ? Ink::LightTaskbar : Ink::DarkTaskbar, layout.light), &backdrop));
    target->SetTransform(D2D1::Matrix3x2F::Translation(-x, -y));
    target->FillRoundedRectangle(rounded({0, 0, layout.width, layout.height}, layout.cornerRadius), backdrop.Get());
    auto hr = renderer.draw(target.Get(), layout);
    if (SUCCEEDED(hr) && popup) {
        target->SetTransform(D2D1::Matrix3x2F::Translation(offset.x - x, offset.y - y));
        const auto shape = popup->glass
                               ? rounded({0, 0, popup->width, popup->height}, popup->cornerRadius)
                               : rounded(popup->items.front().rect, popup->items.front().radius);
        target->FillRoundedRectangle(shape, backdrop.Get());
        hr = renderer.draw(target.Get(), *popup);
    }
    check(target->EndDraw());
    check(hr);
    renderer.detach();
    target.Reset();
    writePng(wic.Get(), bitmap.Get(), path);
}

void saveTooltipPreview(Renderer& renderer, Surface& surface, const AppConfig& config, View view,
                        const std::wstring& path) {
    view.hoveredRow = 1;
    const auto card = makeLayout(config, view);
    const auto popup = makeTooltipLayout(surface, formatAccountTooltip(config.rows[1], view.now), view.light, 1000, 800);
    const auto pixels = [](float dip) { return static_cast<LONG>(std::ceil(dip * 2)); };
    const LONG x = config.compact ? 200 : 1400, y = 200;
    const RECT owner{x, y, x + pixels(card.width), y + pixels(card.height)};
    const auto mode = config.compact ? TooltipPlacement::HorizontalBar : TooltipPlacement::SideWing;
    const auto origin = tooltipOrigin(owner, {0, 0, 2000, 1600}, {}, {pixels(popup.width), pixels(popup.height)},
                                      pixels(8), mode);
    savePreviewPng(renderer, card, path, &popup, {(origin.x - x) / 2.0f, (origin.y - y) / 2.0f});
}
} // namespace

Layout makeIconSheetLayout() {
    Layout sheet;
    sheet.width = 336;
    sheet.height = 196;
    sheet.cornerRadius = 12;
    for (int theme = 0; theme < 2; ++theme) {
        const float top = theme == 0 ? 0.0f : 98.0f;
        Item bg;
        bg.mark = Mark::Box;
        bg.rect = {4, top + 4, 328, 90};
        bg.radius = 8;
        bg.ink = theme ? Ink::LightTaskbar : Ink::DarkTaskbar;
        sheet.items.push_back(bg);
        const Ink ink = theme ? Ink::DarkInk : Ink::LightInk;
        Item heading;
        heading.mark = Mark::Text;
        heading.rect = {12, top + 3, 300, 18};
        heading.ink = ink;
        heading.size = 10;
        heading.bold = true;
        heading.text = theme ? L"Light taskbar" : L"Dark taskbar";
        sheet.items.push_back(heading);
        const int sizes[] = {48, 32, 24, 16};
        const float centers[] = {48, 128, 208, 288};
        for (int j = 0; j < 4; ++j) {
            const float side = static_cast<float>(sizes[j]) / 2;
            Item icon;
            icon.mark = theme ? Mark::TrayLight : Mark::TrayDark;
            icon.rect = {centers[j] - side / 2, top + 47 - side / 2, side, side};
            sheet.items.push_back(icon);
            Item size;
            size.mark = Mark::Text;
            size.rect = {centers[j] - 26, top + 69, 52, 18};
            size.ink = ink;
            size.size = 9;
            size.align = Align::Center;
            size.text = std::to_wstring(sizes[j]) + L" px";
            sheet.items.push_back(std::move(size));
        }
    }
    return sheet;
}

int renderAllPreviews(const std::wstring& directory) {
    try {
        createDirectories(directory);
        Renderer renderer;
        Surface menuSurface;
        std::tm local{};
        local.tm_year = 126;
        local.tm_mon = 2;
        local.tm_mday = 18;
        local.tm_hour = 17;
        local.tm_min = 28;
        local.tm_isdst = -1;
        View view;
        view.now = static_cast<int64_t>(std::mktime(&local));
        const auto now = view.now;
        AppConfig config;
        const auto sample = [now](ProviderKind provider, std::vector<QuotaWindow> windows, std::string tier,
                                  std::string email) {
            AccountRow row;
            row.account.provider = provider;
            row.quota.windows = std::move(windows);
            row.quota.tier = std::move(tier);
            row.quota.email = std::move(email);
            row.quota.fetchedEpoch = now;
            return row;
        };
        auto codex = sample(ProviderKind::Codex, {{"5h", 14, now + 17280}, {"Week", 34, now + 597600}}, "Pro",
                            "alex@example.com");
        codex.quota.savedResets = 2;
        codex.quota.resetExpiries = {now + 86400 * 7, now + 86400 * 14};
        config.rows.push_back(std::move(codex));
        config.rows.push_back(sample(ProviderKind::Claude, {{"5h", 62, now + 7980}, {"Week", 18, now + 363600}},
                                     "Max 5×", "studio@example.com"));
        config.rows.push_back(sample(ProviderKind::Antigravity,
                                     {{"Gemini 5h", 8, now + 10980},
                                      {"Gemini Week", 26, now + 532800},
                                      {"Claude 5h", 83, now + 3120},
                                      {"Claude Week", 59, now + 342000}},
                                     "Ultra", "orbit@example.com"));
        for (bool light : {false, true}) {
            view.light = light;
            const std::wstring prefix = light ? L"light-" : L"dark-";
            view.face = Face::Gadget;
            for (bool compact : {false, true}) {
                config.compact = compact;
                auto name = prefix + (compact ? L"compact.png" : L"radial.png");
                const auto card = makeLayout(config, view);
                savePreviewPng(renderer, card, joinPath(directory, name));
                if (!compact) {
                    const auto bar = makeHoverBarLayout(light, false, 0);
                    savePreviewPng(renderer, card, joinPath(directory, prefix + L"radial-hover.png"), &bar,
                                   {card.width - bar.width, -bar.height});
                }
                const auto tooltipName = prefix + (compact ? L"tooltip-compact.png" : L"tooltip-normal.png");
                saveTooltipPreview(renderer, menuSurface, config, view, joinPath(directory, tooltipName));
            }
            config.theme = light ? "light" : "dark";
            view.face = Face::Settings;
            savePreviewPng(renderer, makeLayout(config, view), joinPath(directory, prefix + L"settings.png"));
            savePreviewPng(renderer, makePopupMenuLayout(menuSurface, buildWidgetContextMenu(true), light, 192, 0),
                           joinPath(directory, prefix + L"menu.png"));
        }
        savePreviewPng(renderer, makeIconSheetLayout(), joinPath(directory, L"icon-b1-sheet.png"));
        return 0;
    } catch (...) {
        return 1;
    }
}

} // namespace qg

namespace qg::test {
int runAll();
}

int wmain(int argc, wchar_t** argv) {
    if (argc == 1) return qg::test::runAll();
    if (argc != 3 || std::wstring_view(argv[1]) != L"--render-previews") return 2;
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    const auto result = qg::renderAllPreviews(argv[2]);
    CoUninitialize();
    return result;
}
