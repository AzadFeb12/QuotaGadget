#include "Renderer.h"
#include <windows.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <ctime>
#include <map>
#include <tuple>

using Microsoft::WRL::ComPtr;
namespace {
struct Failure { HRESULT hr; };
void check(HRESULT hr) { if (FAILED(hr)) throw Failure{hr}; }
D2D1_RECT_F bounds(Rect r, float inset = 0) {
    return {r.x + inset, r.y + inset, r.x + r.w - inset, r.y + r.h - inset};
}
D2D1_ROUNDED_RECT rounded(Rect r, float radius, float inset = 0) {
    const float rr = std::max(0.0f, std::min({radius, r.w / 2, r.h / 2}) - inset);
    return {bounds(r, inset), rr, rr};
}
D2D1_COLOR_F color(Ink ink, bool light) {
    using D2D1::ColorF;
    switch (ink) {
    case Ink::Glass:     return light ? ColorF(0xfcfdff, .80f) : ColorF(0x181a20, .78f);
    case Ink::Primary:   return ColorF(light ? 0x14171f : 0xf3f5f8);
    case Ink::Secondary: return light ? ColorF(0x0f172a, .54f) : ColorF(0xffffff, .52f);
    // Small text needs more contrast than the muted control glyphs on light glass.
    case Ink::SecondaryText: return light ? ColorF(0x0f172a, .69f) : ColorF(0xffffff, .52f);
    case Ink::Card:      return light ? ColorF(0x0f172a, .032f) : ColorF(0xffffff, .045f);
    case Ink::Border:    return light ? ColorF(0x0f172a, .10f) : ColorF(0xffffff, .12f);
    case Ink::Specular:  return ColorF(0xffffff, light ? .92f : .14f);
    case Ink::Pill:      return light ? ColorF(0xffffff, .70f) : ColorF(0xffffff, .07f);
    case Ink::Track:     return light ? ColorF(0x0f172a, .10f) : ColorF(0x03060b, .36f);
    case Ink::Accent:    return ColorF(light ? 0x003cff : 0x38bdf8);
    case Ink::DarkTaskbar: return ColorF(0x1c1f27);
    case Ink::LightTaskbar: return ColorF(0xeef2f8);
    case Ink::DarkInk: return ColorF(0x14171f);
    case Ink::LightInk: return ColorF(0xf8fafc);
    default: return ColorF(0xffffff);
    }
}
std::pair<D2D1_COLOR_F, D2D1_COLOR_F> meterColors(Ink ink, bool light) {
    using D2D1::ColorF;
    if (ink == Ink::Mint) return {ColorF(light ? 0x059669 : 0x10b981), ColorF(light ? 0x10b981 : 0x5eead4)};
    if (ink == Ink::Amber) return {ColorF(light ? 0xd97706 : 0xf59e0b), ColorF(light ? 0xf59e0b : 0xfcd34d)};
    return {ColorF(light ? 0xe11d48 : 0xf43f5e), ColorF(light ? 0xf43f5e : 0xfda4af)};
}
ComPtr<IWICImagingFactory> imaging() {
    ComPtr<IWICImagingFactory> wic;
    check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)));
    return wic;
}
ComPtr<IWICBitmapSource> png(IWICImagingFactory* wic, int id) {
    const HMODULE module = GetModuleHandleW(nullptr);
    const auto resource = FindResourceW(module, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
    if (!resource) throw Failure{HRESULT_FROM_WIN32(GetLastError())};
    auto bytes = static_cast<BYTE*>(LockResource(LoadResource(module, resource)));
    if (!bytes) throw Failure{E_FAIL};
    ComPtr<IWICStream> stream;
    check(wic->CreateStream(&stream));
    check(stream->InitializeFromMemory(bytes, SizeofResource(module,resource)));
    ComPtr<IWICBitmapDecoder> decoder;
    check(wic->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder));
    ComPtr<IWICBitmapFrameDecode> frame;
    check(decoder->GetFrame(0, &frame));
    ComPtr<IWICBitmapSource> source;
    check(frame.As(&source));
    return source;
}
ComPtr<IWICBitmapSource> tray(IWICImagingFactory* wic, int id, int size) {
    const auto h = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(id),
        IMAGE_ICON, size, size, LR_DEFAULTCOLOR));
    if (!h) throw Failure{HRESULT_FROM_WIN32(GetLastError())};
    ComPtr<IWICBitmap> bmp;
    const HRESULT hr = wic->CreateBitmapFromHICON(h, &bmp);
    DestroyIcon(h);
    check(hr);
    ComPtr<IWICBitmapSource> source;
    check(bmp.As(&source));
    return source;
}
}

struct Renderer::State {
    ComPtr<ID2D1RenderTarget> target;
    ComPtr<ID2D1Factory> factory;
    ComPtr<ID2D1SolidColorBrush> brush;
    ComPtr<ID2D1StrokeStyle> stroke;
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IDWriteFactory> write;
    ComPtr<IDWriteTypography> numbers;
    using FontKey = std::tuple<float, bool, Align>;
    std::map<FontKey, ComPtr<IDWriteTextFormat>> fonts;
    using TextKey = std::tuple<std::wstring, FontKey, float, float>;
    std::map<TextKey, ComPtr<IDWriteTextLayout>> texts;
    std::map<std::pair<int,int>, ComPtr<ID2D1Bitmap>> icons;
    std::map<std::pair<Ink,bool>, ComPtr<ID2D1LinearGradientBrush>> gradients;

    void attach(ID2D1RenderTarget* rt) {
        if (target.Get() == rt && brush && stroke && write && numbers) return;
        icons.clear(); gradients.clear(); brush.Reset(); stroke.Reset(); factory.Reset();
        target = rt;
        rt->GetFactory(&factory);
        check(rt->CreateSolidColorBrush(D2D1::ColorF(0xffffff), &brush));
        auto style = D2D1::StrokeStyleProperties();
        style.startCap = style.endCap = D2D1_CAP_STYLE_ROUND;
        style.lineJoin = D2D1_LINE_JOIN_ROUND;
        check(factory->CreateStrokeStyle(style, nullptr, 0, &stroke));
        if (!write) check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(write.GetAddressOf())));
        if (!numbers) {
            check(write->CreateTypography(&numbers));
            check(numbers->AddFontFeature({DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES, 1}));
        }
        if (!wic) wic = imaging();
    }
    ID2D1LinearGradientBrush* gradient(Ink ink, bool light, D2D1_POINT_2F start, D2D1_POINT_2F end, float opacity) {
        auto& g = gradients[{ink,light}];
        if (!g) {
            auto colors = ink == Ink::Specular ? std::make_pair(color(ink,light), color(Ink::Border,light)) :
                meterColors(ink,light);
            D2D1_GRADIENT_STOP stops[]{{0,colors.first},{1,colors.second}};
            ComPtr<ID2D1GradientStopCollection> collection;
            check(target->CreateGradientStopCollection(stops, 2, &collection));
            check(target->CreateLinearGradientBrush({start,end},collection.Get(),&g));
        }
        g->SetStartPoint(start); g->SetEndPoint(end); g->SetOpacity(opacity);
        return g.Get();
    }
    void label(const Item& e) {
        if (e.text.empty() || e.rect.w <= 0 || e.rect.h <= 0) return;
        const FontKey key{e.size,e.bold,e.align};
        auto& font = fonts[key];
        if (!font) {
            check(write->CreateTextFormat(L"Segoe UI Variable Text", nullptr,
                e.bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL, e.size, L"en-US", &font));
            check(font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER));
            check(font->SetTextAlignment(e.align == Align::Left ? DWRITE_TEXT_ALIGNMENT_LEADING :
                e.align == Align::Right ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_CENTER));
            check(font->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
            ComPtr<IDWriteInlineObject> ellipsis;
            check(write->CreateEllipsisTrimmingSign(font.Get(), &ellipsis));
            const DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER,0,0};
            check(font->SetTrimming(&trim, ellipsis.Get()));
        }
        if (texts.size() > 384) texts.clear();
        auto& layout = texts[{e.text,key,e.rect.w,e.rect.h}];
        if (!layout) {
            const UINT32 length = static_cast<UINT32>(e.text.size());
            check(write->CreateTextLayout(e.text.data(), length, font.Get(), e.rect.w, e.rect.h, &layout));
            check(layout->SetTypography(numbers.Get(), {0,length}));
        }
        target->DrawTextLayout({e.rect.x,e.rect.y}, layout.Get(), brush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    void icon(const Item& e, bool light) {
        int id = e.mark == Mark::Codex ? 201 : e.mark == Mark::Claude ? 202 : e.mark == Mark::Antigravity ? 203 :
            e.mark == Mark::TrayDark ? 102 : 103;
        float dpiX = 96, dpiY = 96;
        target->GetDpi(&dpiX,&dpiY);
        const int size = std::max(1, static_cast<int>(std::lround(e.rect.w * dpiX / 96)));
        auto& iconBitmap = icons[{id,size}];
        if (!iconBitmap) {
            // There is no 64 px ICO frame. Downsample the 256 px artwork for that sample.
            auto source = id >= 201 ? png(wic.Get(),id) : tray(wic.Get(),id,size == 64 ? 256 : size);
            ComPtr<IWICBitmapScaler> scaler;
            check(wic->CreateBitmapScaler(&scaler));
            check(scaler->Initialize(source.Get(),static_cast<UINT>(size),static_cast<UINT>(size),WICBitmapInterpolationModeFant));
            ComPtr<IWICFormatConverter> pixels;
            check(wic->CreateFormatConverter(&pixels));
            check(pixels->Initialize(scaler.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                nullptr, 0, WICBitmapPaletteTypeCustom));
            check(target->CreateBitmapFromWicBitmap(pixels.Get(),D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96),&iconBitmap));
        }
        const auto r = bounds(e.rect);
        if (e.mark == Mark::Codex) {
            brush->SetColor(color(light ? Ink::DarkInk : Ink::LightInk,light));
            auto aa = target->GetAntialiasMode();
            target->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
            target->FillOpacityMask(iconBitmap.Get(),brush.Get(),D2D1_OPACITY_MASK_CONTENT_GRAPHICS,&r,nullptr);
            target->SetAntialiasMode(aa);
        } else target->DrawBitmap(iconBitmap.Get(),r,e.opacity);
        if (light && e.mark == Mark::Antigravity) {
            brush->SetColor(color(Ink::Border,light));
            target->DrawRoundedRectangle(rounded(e.rect, 3.5f, .5f),brush.Get(),1);
        }
    }
    void glyph(const Item& e) {
        const float x = e.rect.x + e.rect.w / 2, y = e.rect.y + e.rect.h / 2;
        auto line = [&](float x1, float y1, float x2, float y2, float thickness=1.5f) {
            target->DrawLine({x+x1,y+y1},{x+x2,y+y2},brush.Get(),thickness,stroke.Get());
        };
        if (e.mark == Mark::Up || e.mark == Mark::Down) {
            float sign = e.mark == Mark::Up ? 1.0f : -1.0f;
            line(-4.5f,2*sign,0,-2.5f*sign); line(0,-2.5f*sign,4.5f,2*sign);
        } else if (e.mark == Mark::Close) {
            line(-3,-3,3,3); line(-3,3,3,-3);
        } else if (e.mark == Mark::Grip) {
            for (int i = -1; i <= 1; ++i) for (float dx : {-2.0f,2.0f})
                target->FillEllipse({{x+dx,y+static_cast<float>(i)*4},1,1},brush.Get());
        } else {
            ComPtr<ID2D1PathGeometry> path;
            check(factory->CreatePathGeometry(&path));
            ComPtr<ID2D1GeometrySink> sink;
            check(path->Open(&sink));
            if (e.mark == Mark::Refresh) {
                sink->BeginFigure({x+4.8f,y-2.7f},D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddArc({{x+4.7f,y+3.0f},{5.4f,5.4f},0,D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE,D2D1_ARC_SIZE_LARGE});
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
            } else {
                constexpr float pi = 3.14159265f;
                for (int tooth = 0; tooth < 8; ++tooth) {
                    for (int step = 0; step < 4; ++step) {
                        const float angle = (static_cast<float>(tooth) + static_cast<float>(step)/4) * pi / 4;
                        float radius = (step == 1 || step == 2) ? 6.6f : 5.1f;
                        D2D1_POINT_2F point{x+std::cos(angle)*radius,y+std::sin(angle)*radius};
                        if (tooth == 0 && step == 0) sink->BeginFigure(point,D2D1_FIGURE_BEGIN_HOLLOW);
                        else sink->AddLine(point);
                    }
                }
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            }
            check(sink->Close());
            D2D1_MATRIX_3X2_F previous;
            target->GetTransform(&previous);
            if (e.angle != 0) target->SetTransform(D2D1::Matrix3x2F::Rotation(e.angle,{x,y}) * previous);
            target->DrawGeometry(path.Get(),brush.Get(),1.3f,stroke.Get());
            if (e.mark == Mark::Refresh) { line(4.9f,-5.9f,4.9f,-2.1f); line(4.9f,-2.1f,1.1f,-2.1f); }
            else target->DrawEllipse({{x,y},2.2f,2.2f},brush.Get(),1.4f);
            if (e.angle != 0) target->SetTransform(previous);
        }
    }
    void paint(const Layout& layout) {
        const bool light = layout.light;
        target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        Rect full{0,0,layout.width,layout.height};
        const float rad = layout.height == 36 ? 18.0f : 16.0f;
        brush->SetOpacity(1);
        brush->SetColor(color(Ink::Glass,light));
        target->FillRoundedRectangle(rounded(full,rad),brush.Get());
        target->DrawRoundedRectangle(rounded(full,rad,.5f),gradient(Ink::Specular,light,{0,0},{0,17},1),1);
        bool clipped = false;
        try {
            for (const auto& e : layout.items) {
                if (e.clipped != clipped) {
                    if (e.clipped) target->PushAxisAlignedClip(bounds(layout.viewport),D2D1_ANTIALIAS_MODE_ALIASED);
                    else target->PopAxisAlignedClip();
                    clipped = e.clipped;
                }
                if (clipped && (e.rect.y + e.rect.h < layout.viewport.y || e.rect.y > layout.viewport.y + layout.viewport.h ||
                    e.rect.x + e.rect.w < layout.viewport.x || e.rect.x > layout.viewport.x + layout.viewport.w)) continue;
                brush->SetColor(color(e.ink, light));
                brush->SetOpacity(e.opacity);
                switch (e.mark) {
                case Mark::Text: label(e); break;
                case Mark::Box: target->FillRoundedRectangle(rounded(e.rect,e.radius),brush.Get()); break;
                case Mark::Outline: target->DrawRoundedRectangle(rounded(e.rect,e.radius,.5f),brush.Get(),1); break;
                case Mark::Meter:
                    target->FillRoundedRectangle(rounded(e.rect,e.radius),gradient(e.ink,light,
                        {e.rect.x,e.rect.y},{e.rect.x+e.rect.w,e.rect.y},e.opacity));
                    break;
                case Mark::Codex: case Mark::Claude: case Mark::Antigravity: case Mark::TrayDark: case Mark::TrayLight:
                    icon(e,light); break;
                default: glyph(e); break;
                }
            }
        } catch (...) {
            if (clipped) target->PopAxisAlignedClip();
            throw;
        }
        if (clipped) target->PopAxisAlignedClip();
    }
};

Renderer::Renderer() = default;
Renderer::~Renderer() = default;
void Renderer::detach() { state.reset(); }
HRESULT Renderer::draw(ID2D1RenderTarget* rt, const Layout& layout) {
    if (!rt) return E_POINTER;
    try {
        if (!state) state = std::make_unique<State>();
        state->attach(rt);
        state->paint(layout);
        return S_OK;
    } catch (const Failure& error) { return error.hr; }
    catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
}

namespace {
void writePng(IWICImagingFactory* wic, IWICBitmap* bitmap, const fs::path& path) {
    ComPtr<IWICStream> stream;
    check(wic->CreateStream(&stream));
    check(stream->InitializeFromFilename(path.c_str(),GENERIC_WRITE));
    ComPtr<IWICBitmapEncoder> encoder;
    check(wic->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder));
    check(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache));
    ComPtr<IWICBitmapFrameEncode> frame;
    check(encoder->CreateNewFrame(&frame,nullptr));
    check(frame->Initialize(nullptr));
    UINT w=0,h=0;
    check(bitmap->GetSize(&w,&h));
    check(frame->SetSize(w,h));
    check(frame->SetResolution(192,192));
    auto format = GUID_WICPixelFormat32bppBGRA;
    check(frame->SetPixelFormat(&format));
    check(frame->WriteSource(bitmap,nullptr));
    check(frame->Commit()); check(encoder->Commit());
}
void renderFile(IWICImagingFactory* wic, ID2D1Factory* d2d, Renderer& renderer, const Layout& layout, const fs::path& path) {
    ComPtr<IWICBitmap> bitmap;
    check(wic->CreateBitmap(static_cast<UINT>(std::ceil(layout.width*2)),static_cast<UINT>(std::ceil(layout.height*2)),
        GUID_WICPixelFormat32bppPBGRA,WICBitmapCacheOnLoad,&bitmap));
    check(bitmap->SetResolution(192,192));
    ComPtr<ID2D1RenderTarget> target;
    check(d2d->CreateWicBitmapRenderTarget(bitmap.Get(),D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),192,192),&target));
    target->BeginDraw();
    target->Clear(D2D1::ColorF(0,0));
    // A neutral desktop under the acrylic tint keeps both previews true to the selected theme.
    ComPtr<ID2D1SolidColorBrush> backdrop;
    check(target->CreateSolidColorBrush(color(layout.light ? Ink::LightTaskbar : Ink::DarkTaskbar,layout.light),&backdrop));
    target->FillRoundedRectangle(rounded({0,0,layout.width,layout.height}, layout.height == 36 ? 18.0f : 16.0f),backdrop.Get());
    auto hr = renderer.draw(target.Get(),layout);
    check(target->EndDraw());
    check(hr);
    renderer.detach();
    target.Reset();
    writePng(wic,bitmap.Get(),path);
}
Layout iconSheet() {
    Layout sheet;
    sheet.width = 336; sheet.height = 346;
    for (int theme = 0; theme < 2; ++theme) {
        const float top = theme == 0 ? 0.0f : 173.0f;
        Item bg; bg.mark = Mark::Box; bg.rect = {0,top,336,173}; bg.ink = theme ? Ink::LightTaskbar : Ink::DarkTaskbar;
        sheet.items.push_back(bg);
        const Ink ink = theme ? Ink::DarkInk : Ink::LightInk;
        Item heading; heading.mark = Mark::Text; heading.rect = {12,top+3,300,18}; heading.ink = ink;
        heading.size = 10; heading.bold = true; heading.text = theme ? L"Light taskbar" : L"Dark taskbar";
        sheet.items.push_back(heading);
        const int sizes[] = {256,64,32,16};
        const float centers[] = {78,185,248,301};
        for (int j=0; j<4; ++j) {
            const float side = static_cast<float>(sizes[j])/2;
            Item icon; icon.mark = theme ? Mark::TrayLight : Mark::TrayDark;
            icon.rect = {centers[j]-side/2,top+87-side/2,side,side};
            sheet.items.push_back(icon);
            Item size; size.mark=Mark::Text; size.rect={centers[j]-26,top+150,52,18}; size.ink=ink;
            size.size=9; size.align=Align::Center; size.text=std::to_wstring(sizes[j])+L" px";
            sheet.items.push_back(std::move(size));
        }
    }
    return sheet;
}
}

int renderPreviews(const fs::path& directory) {
    try {
        fs::create_directories(directory);
        auto wic = imaging();
        ComPtr<ID2D1Factory> d2d;
        check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,d2d.GetAddressOf()));
        Renderer renderer;
        std::tm local{};
        local.tm_year = 126; local.tm_mon = 2; local.tm_mday = 18;
        local.tm_hour = 17; local.tm_min = 28; local.tm_isdst = -1;
        View view;
        view.now = static_cast<int64_t>(std::mktime(&local));
        const auto now = view.now;
        Config config;
        config.rows = {
            {{Provider::Codex,{}}, {{{"5h",14,now+17280},{"Week",34,now+597600}},
                "Pro","alex@example.com","",2,{now+86400*7,now+86400*14},now}},
            {{Provider::Claude,{}}, {{{"5h",62,now+7980},{"Week",18,now+363600}},
                "Max 5×","studio@work.dev","",-1,{},now}},
            {{Provider::Antigravity,{}}, {{{"Gemini 5h",8,now+10980},{"Gemini Week",26,now+532800},
                {"Claude/GPT 5h",83,now+3120},{"Claude/GPT Week",59,now+342000}},
                "Ultra","orbit@example.com","",-1,{},now}}
        };
        for (bool light : {false,true}) {
            view.light = light;
            const std::wstring prefix = light ? L"light-" : L"dark-";
            for (auto face : {Face::Expanded,Face::Compact,Face::Settings}) {
                view.face = face;
                auto name = prefix + (face == Face::Expanded ? L"expanded.png" : face == Face::Compact ? L"compact.png" : L"settings.png");
                renderFile(wic.Get(),d2d.Get(),renderer,makeLayout(config,view),directory/name);
            }
        }
        renderFile(wic.Get(),d2d.Get(),renderer,iconSheet(),directory/L"icon-b1-sheet.png");
        return 0;
    } catch (...) { return 1; }
}
