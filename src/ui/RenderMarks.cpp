#include "RenderGraphics.h"
#include <wrl/client.h>
#include <cmath>
#include <numbers>

namespace qg {

using Microsoft::WRL::ComPtr;

void drawGlyph(ID2D1RenderTarget* target, ID2D1Factory* factory, ID2D1SolidColorBrush* brush,
               ID2D1StrokeStyle* stroke, const Item& e) {
    const float x = e.rect.x + e.rect.w / 2, y = e.rect.y + e.rect.h / 2;
    auto line = [&](float x1, float y1, float x2, float y2, float thickness = 1.5f) {
        target->DrawLine({x + x1, y + y1}, {x + x2, y + y2}, brush, thickness, stroke);
    };
    if (e.mark == Mark::Close) {
        line(-3, -3, 3, 3);
        line(-3, 3, 3, -3);
    } else if (e.mark == Mark::Collapse || e.mark == Mark::Expand) {
        const float rise = e.mark == Mark::Collapse ? 2.4f : -2.4f;
        line(-4, rise, 0, -rise);
        line(0, -rise, 4, rise);
    } else if (e.mark == Mark::Grip) {
        for (int i = -1; i <= 1; ++i)
            for (float dx : {-2.0f, 2.0f})
                target->FillEllipse({{x + dx, y + static_cast<float>(i) * 4}, 1, 1}, brush);
    } else {
        ComPtr<ID2D1PathGeometry> path;
        check(factory->CreatePathGeometry(&path));
        ComPtr<ID2D1GeometrySink> sink;
        check(path->Open(&sink));
        if (e.mark == Mark::Refresh) {
            sink->BeginFigure({x + 4.8f, y - 2.7f}, D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddArc({{x + 4.7f, y + 3.0f},
                          {5.4f, 5.4f},
                          0,
                          D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE,
                          D2D1_ARC_SIZE_LARGE});
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
        } else {
            constexpr float pi = 3.14159265f;
            for (int tooth = 0; tooth < 8; ++tooth) {
                for (int step = 0; step < 4; ++step) {
                    const float angle = (static_cast<float>(tooth) + static_cast<float>(step) / 4) * pi / 4;
                    float radius = (step == 1 || step == 2) ? 6.6f : 5.1f;
                    D2D1_POINT_2F point{x + std::cos(angle) * radius, y + std::sin(angle) * radius};
                    if (tooth == 0 && step == 0)
                        sink->BeginFigure(point, D2D1_FIGURE_BEGIN_HOLLOW);
                    else
                        sink->AddLine(point);
                }
            }
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        }
        check(sink->Close());
        D2D1_MATRIX_3X2_F previous;
        target->GetTransform(&previous);
        if (e.angle != 0) target->SetTransform(D2D1::Matrix3x2F::Rotation(e.angle, {x, y}) * previous);
        target->DrawGeometry(path.Get(), brush, 1.3f, stroke);
        if (e.mark == Mark::Refresh) {
            line(4.9f, -5.9f, 4.9f, -2.1f);
            line(4.9f, -2.1f, 1.1f, -2.1f);
        } else
            target->DrawEllipse({{x, y}, 2.2f, 2.2f}, brush, 1.4f);
        if (e.angle != 0) target->SetTransform(previous);
    }
}
void drawArc(ID2D1RenderTarget* target, const Item& e, bool light) {
    float dpiX, dpiY;
    target->GetDpi(&dpiX, &dpiY);
    const float pixelX = 96 / dpiX, pixelY = 96 / dpiY, feather = (pixelX + pixelY) / 2;
    const float left = std::floor(e.rect.x / pixelX), top = std::floor(e.rect.y / pixelY);
    const UINT width = static_cast<UINT>(std::ceil((e.rect.x + e.rect.w) / pixelX) - left);
    const UINT height = static_cast<UINT>(std::ceil((e.rect.y + e.rect.h) / pixelY) - top);
    const float cx = e.rect.x + e.rect.w / 2, cy = e.rect.y + e.rect.h / 2;
    constexpr float pi = std::numbers::pi_v<float>;
    const float start = e.angle * pi / 180, sweep = e.sweep * pi / 180;
    auto point = [&](float t) {
        const float a = start + t * sweep;
        return D2D1::Point2F(e.radius * std::cos(a), e.radius * std::sin(a));
    };
    const auto first = point(0), tip = point(e.fraction), last = point(1);
    auto pixels = std::make_unique<uint32_t[]>(static_cast<size_t>(width) * height);
    for (UINT y = 0; y < height; ++y) {
        for (UINT x = 0; x < width; ++x) {
            const float dx = (left + static_cast<float>(x) + .5f) * pixelX - cx;
            const float dy = (top + static_cast<float>(y) + .5f) * pixelY - cy;
            const float radial = std::abs(std::hypot(dx, dy) - e.radius);
            auto coverage = [&](float distance) {
                return std::clamp((e.size / 2 - distance) / feather + .5f, 0.0f, 1.0f);
            };
            if (coverage(radial) == 0) continue;
            float angle = std::atan2(dy, dx) - start;
            if (sweep < 0) angle = -angle;
            if (angle < 0) angle += 2 * pi;
            if (angle >= 2 * pi) angle -= 2 * pi;
            const float along = angle / std::abs(sweep);
            auto distance = [&](D2D1_POINT_2F p) { return std::hypot(dx - p.x, dy - p.y); };
            const float fromStart = distance(first);
            const float track = coverage(along <= 1 ? radial : std::min(fromStart, distance(last)));
            if (track == 0) continue;
            float active = 0, t = along;
            if (e.fraction > 0) {
                if (along <= e.fraction)
                    active = coverage(radial);
                else {
                    const float fromTip = distance(tip);
                    active = coverage(std::min(fromStart, fromTip));
                    t = fromStart < fromTip ? 0 : e.fraction;
                }
            }
            // Both strokes cover the same centerline. Composite their disjoint coverage
            // once to avoid a dark outline on the antialiased edge of the colored stroke.
            const float exposed = std::max(0.0f, track - active) * (light ? .12f : 1.0f);
            const uint32_t recessed = light ? 0x0f172a : 0x545463;
            const uint32_t fill = quotaGradient(light, t, true);
            uint32_t pixel = static_cast<uint32_t>(std::lround(255 * (active + exposed))) << 24;
            for (auto shift : {16, 8, 0}) {
                const float channel = static_cast<float>((fill >> shift) & 255) * active +
                                      static_cast<float>((recessed >> shift) & 255) * exposed;
                pixel |= static_cast<uint32_t>(std::lround(channel)) << shift;
            }
            pixels[static_cast<size_t>(y) * width + x] = pixel;
        }
    }
    ComPtr<ID2D1Bitmap> bitmap;
    const auto properties = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), dpiX, dpiY);
    check(target->CreateBitmap({width, height}, pixels.get(), width * 4, properties, &bitmap));
    const auto rect = D2D1::RectF(left * pixelX, top * pixelY, (left + static_cast<float>(width)) * pixelX,
                                  (top + static_cast<float>(height)) * pixelY);
    target->DrawBitmap(bitmap.Get(), rect, 1, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
}

} // namespace qg
