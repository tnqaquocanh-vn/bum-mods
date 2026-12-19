#define NOMINMAX
#define GDIPVER 0x0110
#include <windows.h>
#include <algorithm>
#include <cmath>
using std::max;
using std::min;
#include <gdiplus.h>

#include "hub_view.h"

using namespace Gdiplus;

namespace hub_view {
namespace {

constexpr float kTop = 82, kBottom = 408;               // the part that scrolls
constexpr float kRowH = 33, kSecH = 30;
constexpr float kSliderX = 270, kSliderW = 118, kRight = kMainW - 30;
constexpr float kModY = 92, kModH = 42;

const Color kText(255, 240, 243, 246), kDim(255, 141, 151, 163), kAccent(255, 255, 107, 139), kAccent2(255, 255, 159, 92);
const Color kSoft(255, 205, 211, 219), kWhite(255, 255, 255, 255), kOff(255, 62, 69, 85);
const Color kSideBg(244, 15, 18, 25), kMainBg(240, 21, 25, 34), kLine(255, 41, 47, 60);

struct Face {
    std::unique_ptr<FontFamily> f;
    int style = FontStyleRegular;
    float ascent = 0.8f, cap = 0.7f;
    explicit Face(bool bold)
    {
        for (const wchar_t* n : {bold ? L"Segoe UI" : L"Segoe UI Semibold", L"Segoe UI"}) {
            f = std::make_unique<FontFamily>(n);
            style = bold ? FontStyleBold : FontStyleRegular;
            if (f->GetLastStatus() == Ok && f->IsStyleAvailable(style))
                break;
        }
        if (f->GetLastStatus() != Ok)
            f.reset(FontFamily::GenericSansSerif()->Clone());
        GraphicsPath p;
        p.AddString(L"H", -1, f.get(), style, 1000.0f, PointF(0, 0), StringFormat::GenericTypographic());
        RectF b;
        p.GetBounds(&b);
        ascent = (b.Y + b.Height) / 1000;
        cap = b.Height / 1000;
    }
};

struct Kit {
    ULONG_PTR token = 0;
    std::unique_ptr<Face> bold, plain;
    Kit()
    {
        GdiplusStartupInput in;
        GdiplusStartup(&token, &in, nullptr);
        bold = std::make_unique<Face>(true);
        plain = std::make_unique<Face>(false);
    }
};
Kit& K() { static Kit* k = new Kit; return *k; }        // lives as long as the game

void Box(Graphics& g, const Brush& b, float x, float y, float w, float h, float r)
{
    if (w <= 0)
        return;
    GraphicsPath p;
    const float d = std::min({r * 2, w, h});
    p.AddArc(x, y, d, d, 180, 90);
    p.AddArc(x + w - d, y, d, d, 270, 90);
    p.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    p.AddArc(x, y + h - d, d, d, 90, 90);
    p.CloseFigure();
    g.FillPath(&b, &p);
}

void Box(Graphics& g, const Color& c, float x, float y, float w, float h, float r)
{
    const SolidBrush b(c);
    Box(g, b, x, y, w, h, r);
}

// y = middle of the capital letters. align: 0 left, 1 right, 2 centre. Returns the width.
float Text(Graphics& g, const Face& f, const std::wstring& s, float em, float x, float y, const Color& c, int align = 0,
           float max_w = 0)
{
    if (s.empty())
        return 0;
    GraphicsPath p(FillModeWinding);
    p.AddString(s.c_str(), -1, f.f.get(), f.style, em, PointF(0, 0), StringFormat::GenericTypographic());
    RectF b;
    p.GetBounds(&b);
    const float k = max_w > 0 && b.Width > max_w ? max_w / b.Width : 1;
    const float dx = x - (align == 1 ? b.X + b.Width : align == 2 ? b.X + b.Width / 2 : b.X) * k;
    Matrix m(k, 0, 0, k, dx, y - (f.ascent - f.cap / 2) * em * k);
    p.Transform(&m);
    SolidBrush br(c);
    g.FillPath(&br, &p);
    return b.Width * k;
}

void Chevron(Graphics& g, float x, float y, float dir, const Color& c)
{
    Pen p(c, 1.9f);
    p.SetStartCap(LineCapRound);
    p.SetEndCap(LineCapRound);
    p.SetLineJoin(LineJoinRound);
    const PointF t[] = {{x - 2.5f * dir, y - 4.5f}, {x + 2.5f * dir, y}, {x - 2.5f * dir, y + 4.5f}};
    g.DrawLines(&p, t, 3);
}

bool NewSection(const HubView& v, size_t i)
{
    return !v.items[i].section.empty() && (i == 0 || v.items[i].section != v.items[i - 1].section);
}

// Top of every row before scrolling; returns the full height.
float Layout(const HubView& v, std::vector<float>& top)
{
    float y = 0;
    for (size_t i = 0; i < v.items.size(); ++i) {
        if (NewSection(v, i))
            y += kSecH;
        top.push_back(y);
        y += kRowH;
    }
    return y;
}

float Scroll(const HubView& v, const std::vector<float>& top, float all)
{
    const float view = kBottom - kTop;
    if (all <= view || top.empty() || v.side)
        return 0;
    // The chosen row sits in the middle where possible.
    const float at = top[static_cast<size_t>(std::clamp(v.row, 0, static_cast<int>(top.size()) - 1))];
    return std::clamp(at + kRowH / 2 - view / 2, 0.0f, all - view);
}

struct Sheet {
    std::unique_ptr<Bitmap> b;
    std::unique_ptr<Graphics> g;
    int w, h;
    Sheet(float uw, float uh, float scale) : w(static_cast<int>(std::ceil(uw * scale))), h(static_cast<int>(std::ceil(uh * scale)))
    {
        b = std::make_unique<Bitmap>(w, h, PixelFormat32bppPARGB);
        g = std::make_unique<Graphics>(b.get());
        g->Clear(Color(0, 0, 0, 0));
        g->SetSmoothingMode(SmoothingModeAntiAlias8x8);
        g->SetPixelOffsetMode(PixelOffsetModeHighQuality);
        g->ScaleTransform(scale, scale);
    }
    void Out(Picture& out)
    {
        g->Flush(FlushIntentionSync);
        out.w = w;
        out.h = h;
        out.rgba.resize(static_cast<size_t>(w) * h * 4);
        Rect rc(0, 0, w, h);
        BitmapData d{};
        if (b->LockBits(&rc, ImageLockModeRead, PixelFormat32bppARGB, &d) != Ok)
            return;
        for (int y = 0; y < h; ++y) {
            const uint8_t* s = static_cast<uint8_t*>(d.Scan0) + static_cast<ptrdiff_t>(y) * d.Stride;
            uint8_t* o = &out.rgba[static_cast<size_t>(y) * w * 4];
            for (int x = 0; x < w; ++x, s += 4, o += 4) {
                o[0] = s[2];
                o[1] = s[1];
                o[2] = s[0];
                o[3] = s[3];
            }
        }
        b->UnlockBits(&d);
    }
};

} // namespace

float Scale(float screen_h) { return std::clamp(screen_h / 1080.0f, 0.5f, 2.0f); }
float SliderAt(float x) { return std::clamp((x - kSideW - kSliderX) / kSliderW, 0.0f, 1.0f); }

HubHit Hit(const HubView& v, float x, float y)
{
    if (x >= 10 && x < kSideW - 10 && y >= kModY && y < kModY + kModH * v.mods.size())
        return {HubHit::Mod, static_cast<int>((y - kModY) / kModH)};
    x -= kSideW;
    if (x < 12 || x >= kMainW - 12 || y < kTop || y >= kBottom)
        return {};
    std::vector<float> top;
    const float all = Layout(v, top), at = y - kTop + Scroll(v, top, all);
    for (size_t i = 0; i < top.size(); ++i)
        if (at >= top[i] && at < top[i] + kRowH) {
            const HubItem& it = v.items[i];
            const int n = static_cast<int>(i);
            if (it.fill >= 0 && x >= kSliderX - 10 && x <= kSliderX + kSliderW + 10)
                return {HubHit::Slider, n, SliderAt(x + kSideW)};
            if (it.fill < 0 && it.on < 0 && it.swatch < 0 && x >= 240)
                return {x < 340 ? HubHit::Less : HubHit::More, n};
            return {HubHit::Row, n};
        }
    return {};
}

void DrawSide(const HubView& v, float scale, Picture& out)
{
    Kit& k = K();
    Sheet s(kSideW, kH, scale);
    Graphics& g = *s.g;
    {   // only the outer corners are round
        GraphicsPath p;
        p.AddArc(0.0f, 0.0f, 36.0f, 36.0f, 180, 90);
        p.AddLine(kSideW + 2, 0.0f, kSideW + 2, kH);
        p.AddArc(0.0f, kH - 36, 36.0f, 36.0f, 90, 90);
        p.CloseFigure();
        SolidBrush b(kSideBg);
        g.FillPath(&b, &p);
    }
    // Same sign as the app's icon: a setting sun behind the B
    LinearGradientBrush night(PointF(22, 26), PointF(22, 62), Color(255, 74, 30, 110), Color(255, 30, 14, 56));
    Box(g, night, 22, 26, 36, 36, 9);
    LinearGradientBrush sun(PointF(40, 29), PointF(40, 59), Color(255, 255, 208, 130), Color(255, 255, 79, 134));
    g.FillEllipse(&sun, 25.5f, 29.5f, 29.0f, 29.0f);
    Text(g, *k.bold, L"B", 23, 40, 44, kWhite, 2);
    Text(g, *k.bold, L"BUM MODS", 16, 70, 37, kText);
    Text(g, *k.plain, L"Phát triển bởi Bum", 11.5f, 70, 55, kDim);
    for (size_t i = 0; i < v.mods.size(); ++i) {
        const float y = kModY + kModH * i, mid = y + kModH / 2 - 2;
        const bool on = static_cast<int>(i) == v.mod;
        if (on) {
            Box(g, v.side ? Color(255, 43, 49, 64) : Color(255, 30, 35, 46), 12, y, kSideW - 24, kModH - 4, 10);
            Box(g, kAccent, 12, y + 10, 3, kModH - 24, 1.5f);
        }
        Text(g, *k.plain, v.mods[i], 15, 28, mid, on ? kText : kDim, 0, kSideW - 62);
        if (on)
            Chevron(g, kSideW - 28, mid, 1, kDim);
    }
    Text(g, *k.plain, L"F3  đóng bảng", 12.5f, 24, kH - 26, kDim);
    s.Out(out);
}

static void DrawItem(Graphics& g, Kit& k, const HubItem& it, float mid, bool on)
{
    const Color c = on ? kText : kDim;
    Text(g, *k.plain, it.label, 15, 28, mid, on ? kText : kSoft, 0, 225);
    if (it.on >= 0) {
        const float x = kRight - 42;
        Box(g, it.on ? kAccent : kOff, x, mid - 11, 42, 22, 11);
        Box(g, kWhite, x + (it.on ? 23.0f : 3.0f), mid - 8, 16, 16, 8);
        Text(g, *k.plain, it.value, 13.5f, x - 12, mid, kDim, 1, 120);
    } else if (it.fill >= 0) {
        const float f = std::clamp(it.fill, 0.0f, 1.0f);
        Box(g, kOff, kSliderX, mid - 2.5f, kSliderW, 5, 2.5f);
        Box(g, kAccent, kSliderX, mid - 2.5f, std::max(5.0f, kSliderW * f), 5, 2.5f);
        Box(g, kWhite, kSliderX + kSliderW * f - 7, mid - 7, 14, 14, 7);
        Text(g, *k.plain, it.value, 14, kRight, mid, c, 1, 66);
    } else if (it.swatch >= 0) {
        const auto s = static_cast<uint32_t>(it.swatch);
        Box(g, Color(255, 92, 100, 118), kRight - 43, mid - 12, 43, 24, 8);
        Box(g, Color(255, static_cast<BYTE>(s >> 16), static_cast<BYTE>(s >> 8), static_cast<BYTE>(s)), kRight - 41.5f, mid - 10.5f, 40, 21, 6.5f);
        Text(g, *k.plain, it.value, 14, kRight - 54, mid, kDim, 1, 170);
    } else {
        Chevron(g, kRight - 4, mid, 1, c);
        const float w = Text(g, *k.plain, it.value, 14, kRight - 20, mid, c, 1, 178);
        Chevron(g, kRight - 36 - w, mid, -1, c);
    }
}

void DrawMain(const HubView& v, float scale, Picture& out)
{
    Kit& k = K();
    Sheet s(kMainW, kH, scale);
    Graphics& g = *s.g;
    {
        GraphicsPath p;
        p.AddLine(0.0f, kH, 0.0f, 0.0f);
        p.AddArc(kMainW - 36, 0.0f, 36.0f, 36.0f, 270, 90);
        p.AddArc(kMainW - 36, kH - 36, 36.0f, 36.0f, 0, 90);
        p.CloseFigure();
        SolidBrush b(kMainBg);
        g.FillPath(&b, &p);
    }
    Text(g, *k.bold, v.title, 23, 28, 36, kText, 0, kMainW - 56);
    Text(g, *k.plain, v.info, 13, 28, 63, kDim, 0, kMainW - 56);

    std::vector<float> top;
    const float all = Layout(v, top), scroll = Scroll(v, top, all), view = kBottom - kTop;
    const GraphicsState before = g.Save();
    g.SetClip(RectF(0, kTop - 4, kMainW, view + 8));
    for (size_t i = 0; i < v.items.size(); ++i) {
        const float y = kTop + top[i] - scroll, mid = y + kRowH / 2 - 1;
        if (NewSection(v, i)) {
            const float sy = y - kSecH / 2 + 3, w = Text(g, *k.bold, v.items[i].section, 11.5f, 28, sy, kAccent);
            Pen line(kLine, 1);
            g.DrawLine(&line, 40 + w, sy, kRight, sy);
        }
        const bool on = !v.side && static_cast<int>(i) == v.row;
        if (on)
            Box(g, Color(255, 42, 48, 63), 14, y + 0.5f, kMainW - 28, kRowH - 2, 10);
        DrawItem(g, k, v.items[i], mid, on);
    }
    g.Restore(before);
    if (all > view) {
        const float h = view * view / all;
        Box(g, Color(255, 70, 78, 95), kMainW - 9, kTop + (view - h) * scroll / (all - view), 4, h, 2);
    }

    // What the chosen row does
    if (!v.items.empty()) {
        const std::wstring hint = v.side ? std::wstring(L"Nhấn Enter để vào chỉnh mod này")
                                         : v.items[static_cast<size_t>(std::clamp(v.row, 0, static_cast<int>(v.items.size()) - 1))].hint;
        Box(g, kSideBg, 14, 414, kMainW - 28, 36, 10);
        Text(g, *k.plain, hint, 13, 28, 432, kSoft, 0, kMainW - 56);
    }
    Text(g, *k.plain, v.side ? L"↑ ↓  chọn mod      Enter  vào      Chuột  bấm trực tiếp"
                             : L"↑ ↓  chọn      ← →  chỉnh      Enter  bật / tắt      Backspace  về danh sách",
         12.5f, 28, kH - 26, kDim, 0, kMainW - 56);
    s.Out(out);
}

} // namespace hub_view
