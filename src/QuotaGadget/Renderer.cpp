#include "Renderer.h"
#include <windows.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numbers>
#include <tuple>

using Microsoft::WRL::ComPtr;

uint32_t quotaGradient(bool light, float fraction, bool arcStroke) {
    static constexpr std::array positions{0.0f, .20f, .42f, .68f, 1.0f};
    static constexpr std::array<uint32_t,5> dark{0xf38ba8,0xfab387,0xf9e2af,0xaee4a2,0x94e3ae};
    static constexpr std::array<uint32_t,5> lightText{0xc81e40,0xbd3c18,0xb45309,0x27753b,0x047857};
    static constexpr std::array<uint32_t,5> lightArc{0xdc264f,0xee6034,0xe7970a,0x72ac41,0x059669};
    const auto& colors = light ? (arcStroke ? lightArc : lightText) : dark;
    const float t = std::clamp(fraction, 0.0f, 1.0f);
    size_t i = 1;
    while (i + 1 < positions.size() && t > positions[i]) ++i;
    const float blend = (t - positions[i-1]) / (positions[i] - positions[i-1]);
    uint32_t rgb = 0;
    for (auto shift : {16,8,0}) {
        const float start = static_cast<float>((colors[i-1] >> shift) & 255);
        const float end = static_cast<float>((colors[i] >> shift) & 255);
        rgb |= static_cast<uint32_t>(std::lround(std::lerp(start, end, blend))) << shift;
    }
    return rgb;
}

namespace {
struct Failure { HRESULT hr; };
void check(HRESULT hr) { if (FAILED(hr)) throw Failure{hr}; }
D2D1_RECT_F bounds(Rect r) {
    return {r.x, r.y, r.x + r.w, r.y + r.h};
}
D2D1_ROUNDED_RECT rounded(Rect r, float radius) {
    const float rr = std::min({radius, r.w / 2, r.h / 2});
    return {bounds(r), rr, rr};
}
D2D1_COLOR_F color(Ink ink, bool light) {
    using D2D1::ColorF;
    switch (ink) {
    case Ink::Glass:     return light ? ColorF(0xfafbfe, .88f) : ColorF(0x16181e, .86f);
    case Ink::Primary:   return ColorF(light ? 0x14171f : 0xf3f5f8);
    case Ink::Secondary: return light ? ColorF(0x0f172a, .54f) : ColorF(0xffffff, .52f);
    // Small text needs more contrast than the muted control glyphs on light glass.
    case Ink::SecondaryText: return light ? ColorF(0x0f172a, .69f) : ColorF(0xffffff, .52f);
    case Ink::Divider:   return ColorF(light ? 0x0f172a : 0xffffff, .07f);
    case Ink::Elevated:  return ColorF(0xffffff, light ? .92f : .15f);
    case Ink::Pill:      return light ? ColorF(0x0f172a, .06f) : ColorF(0xffffff, .08f);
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
    using FontKey = std::tuple<float, bool, Align, bool>;
    const wchar_t* monoFamily = nullptr;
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
            auto colors = meterColors(ink,light);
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
        const FontKey key{e.size,e.bold,e.align,e.mono};
        auto& font = fonts[key];
        if (!font) {
            if (e.mono && !monoFamily) {
                ComPtr<IDWriteFontCollection> families;
                check(write->GetSystemFontCollection(&families));
                monoFamily = L"Segoe UI Variable Text";
                for (auto name : {L"Cascadia Mono",L"Consolas"}) {
                    UINT32 index{}; BOOL exists{};
                    check(families->FindFamilyName(name,&index,&exists));
                    if (exists) { monoFamily = name; break; }
                }
            }
            check(write->CreateTextFormat(e.mono ? monoFamily : L"Segoe UI Variable Text", nullptr,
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
            if (!e.rgb) brush->SetColor(color(light ? Ink::DarkInk : Ink::LightInk,light));
            auto aa = target->GetAntialiasMode();
            target->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
            target->FillOpacityMask(iconBitmap.Get(),brush.Get(),D2D1_OPACITY_MASK_CONTENT_GRAPHICS,&r,nullptr);
            target->SetAntialiasMode(aa);
        } else target->DrawBitmap(iconBitmap.Get(),r,e.opacity);
    }
    void rowShadow(const Item& e, bool light) {
        // A few translucent fills keep the shadow on both Direct2D presentation paths.
        brush->SetColor(D2D1::ColorF(0x000000, light ? .028f : .065f));
        for (float spread : {4.0f, 2.5f, 1.0f}) {
            Rect r{e.rect.x-spread,e.rect.y+2-spread,e.rect.w+2*spread,e.rect.h+2*spread};
            target->FillRoundedRectangle(rounded(r,e.radius+spread),brush.Get());
        }
        // Occlude sibling text while the lifted row crosses it.
        auto base = color(Ink::Glass,light);
        base.a = 1;
        brush->SetColor(base);
        target->FillRoundedRectangle(rounded(e.rect,e.radius),brush.Get());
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
    void arc(const Item& e, bool light) {
        float dpiX, dpiY;
        target->GetDpi(&dpiX,&dpiY);
        const float pixelX = 96 / dpiX, pixelY = 96 / dpiY, feather = (pixelX + pixelY) / 2;
        const float left = std::floor(e.rect.x / pixelX), top = std::floor(e.rect.y / pixelY);
        const UINT width = static_cast<UINT>(std::ceil((e.rect.x + e.rect.w) / pixelX) - left);
        const UINT height = static_cast<UINT>(std::ceil((e.rect.y + e.rect.h) / pixelY) - top);
        const float cx = e.rect.x + e.rect.w/2, cy = e.rect.y + e.rect.h/2;
        constexpr float pi = std::numbers::pi_v<float>;
        const float start = e.angle * pi/180, sweep = e.sweep * pi/180;
        auto point = [&](float t) {
            const float a = start + t*sweep;
            return D2D1::Point2F(e.radius*std::cos(a),e.radius*std::sin(a));
        };
        const auto first = point(0), tip = point(e.fraction), last = point(1);
        std::vector<uint32_t> pixels(static_cast<size_t>(width)*height);
        for (UINT y = 0; y < height; ++y) {
            for (UINT x = 0; x < width; ++x) {
                const float dx = (left + static_cast<float>(x) + .5f)*pixelX - cx;
                const float dy = (top + static_cast<float>(y) + .5f)*pixelY - cy;
                const float radial = std::abs(std::hypot(dx,dy) - e.radius);
                auto coverage = [&](float distance) {
                    return std::clamp((e.size/2 - distance)/feather + .5f, 0.0f, 1.0f);
                };
                if (coverage(radial) == 0) continue;
                float angle = std::atan2(dy,dx) - start;
                if (sweep < 0) angle = -angle;
                if (angle < 0) angle += 2*pi;
                if (angle >= 2*pi) angle -= 2*pi;
                const float along = angle / std::abs(sweep);
                auto distance = [&](D2D1_POINT_2F p) { return std::hypot(dx-p.x,dy-p.y); };
                const float fromStart = distance(first);
                const float track = coverage(along <= 1 ? radial : std::min(fromStart,distance(last)));
                if (track == 0) continue;
                float active = 0, t = along;
                if (e.fraction > 0) {
                    if (along <= e.fraction) active = coverage(radial);
                    else {
                        const float fromTip = distance(tip);
                        active = coverage(std::min(fromStart,fromTip));
                        t = fromStart < fromTip ? 0 : e.fraction;
                    }
                }
                // Both strokes cover the same centerline. Composite their disjoint coverage
                // once to avoid a dark outline on the antialiased edge of the colored stroke.
                const float exposed = std::max(0.0f,track-active) * (light ? .12f : 1.0f);
                const uint32_t recessed = light ? 0x0f172a : 0x545463;
                const uint32_t fill = quotaGradient(light,t,true);
                uint32_t pixel = static_cast<uint32_t>(std::lround(255*(active+exposed))) << 24;
                for (auto shift : {16,8,0}) {
                    const float channel = static_cast<float>((fill >> shift) & 255)*active +
                        static_cast<float>((recessed >> shift) & 255)*exposed;
                    pixel |= static_cast<uint32_t>(std::lround(channel)) << shift;
                }
                pixels[static_cast<size_t>(y)*width+x] = pixel;
            }
        }
        ComPtr<ID2D1Bitmap> bitmap;
        const auto properties = D2D1::BitmapProperties(
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),dpiX,dpiY);
        check(target->CreateBitmap({width,height},pixels.data(),width*4,properties,&bitmap));
        const auto rect = D2D1::RectF(left*pixelX,top*pixelY,(left+static_cast<float>(width))*pixelX,
            (top+static_cast<float>(height))*pixelY);
        target->DrawBitmap(bitmap.Get(),rect,1,D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
    }
    void paint(const Layout& layout) {
        const bool light = layout.light;
        target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        Rect full{0,0,layout.width,layout.height};
        brush->SetOpacity(1);
        brush->SetColor(color(Ink::Glass,light));
        target->FillRoundedRectangle(rounded(full,layout.cornerRadius),brush.Get());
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
                brush->SetColor(e.rgb ? D2D1::ColorF(*e.rgb) : color(e.ink,light));
                brush->SetOpacity(e.opacity);
                switch (e.mark) {
                case Mark::Text: label(e); break;
                case Mark::Arc: arc(e,light); break;
                case Mark::Box: target->FillRoundedRectangle(rounded(e.rect,e.radius),brush.Get()); break;
                case Mark::Shadow: rowShadow(e,light); break;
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
}

void savePreviewPng(Renderer& renderer, const Layout& layout, const fs::path& path) {
    auto wic = imaging();
    ComPtr<ID2D1Factory> d2d;
    check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,d2d.GetAddressOf()));
    ComPtr<IWICBitmap> bitmap;
    check(wic->CreateBitmap(static_cast<UINT>(std::ceil(layout.width*2)),static_cast<UINT>(std::ceil(layout.height*2)),
        GUID_WICPixelFormat32bppPBGRA,WICBitmapCacheOnLoad,&bitmap));
    check(bitmap->SetResolution(192,192));
    ComPtr<ID2D1RenderTarget> target;
    check(d2d->CreateWicBitmapRenderTarget(bitmap.Get(),D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),192,192),&target));
    target->BeginDraw();
    target->Clear(D2D1::ColorF(0,0));
    // Composite the glass over a neutral desktop while keeping the corners transparent.
    ComPtr<ID2D1SolidColorBrush> backdrop;
    check(target->CreateSolidColorBrush(color(layout.light ? Ink::LightTaskbar : Ink::DarkTaskbar,layout.light),&backdrop));
    target->FillRoundedRectangle(rounded({0,0,layout.width,layout.height}, layout.cornerRadius),backdrop.Get());
    auto hr = renderer.draw(target.Get(),layout);
    check(target->EndDraw());
    check(hr);
    renderer.detach();
    target.Reset();
    writePng(wic.Get(),bitmap.Get(),path);
}
