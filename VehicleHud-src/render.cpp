#define NOMINMAX
#define GDIPVER 0x0110
#include <windows.h>
#include <algorithm>
#include <cmath>
using std::max;
using std::min;
#include <gdiplus.h>

#include "render.h"

using namespace Gdiplus;

namespace {

struct Hsv { float h, s, v; };   // h in degrees

Hsv ToHsv(uint32_t c)
{
    const float r = (c >> 16 & 255) / 255.0f, g = (c >> 8 & 255) / 255.0f, b = (c & 255) / 255.0f;
    const float v = std::max({r, g, b}), d = v - std::min({r, g, b});
    if (d <= 0)
        return {0, 0, v};
    float h = v == r ? (g - b) / d : v == g ? 2 + (b - r) / d : 4 + (r - g) / d;
    h *= 60;
    return {h < 0 ? h + 360 : h, d / v, v};
}

uint32_t FromHsv(Hsv c)
{
    auto f = [&c](float n) {
        const float k = std::fmod(n + c.h / 60, 6.0f);
        return static_cast<uint32_t>((c.v - c.v * c.s * std::clamp(std::min(k, 4 - k), 0.0f, 1.0f)) * 255 + 0.5f);
    };
    return f(5) << 16 | f(3) << 8 | f(1);
}

} // namespace

uint32_t Wheel::At(float x, float y)
{
    const float dx = x - cx, dy = cy - y;
    float h = std::atan2(dy, dx) * 57.29578f;
    if (h < 0)
        h += 360;
    return FromHsv({h, std::min(1.0f, std::hypot(dx, dy) / r), 1});
}

bool Wheel::Inside(float x, float y) { return std::hypot(x - cx, y - cy) <= r + 6; }

uint32_t Wheel::Turn(uint32_t color, float degrees)
{
    Hsv c = ToHsv(color);
    if (c.s < 0.02f)
        return FromHsv({degrees > 0 ? 0.0f : 355.0f, 1, 1});   // white has no hue: start at red
    c.h = std::fmod(c.h + degrees + 360, 360.0f);
    return FromHsv({c.h, c.s, 1});
}

int DialTop(float limiter)
{
    if (!(limiter > 500.0f) || limiter > 30000.0f)
        return 8;
    return std::clamp(static_cast<int>(std::ceil((limiter + 300.0f) / 1000.0f)), 4, 20);
}

namespace {

// All measures below are in the units of the reference picture: dial centre
// (367,366), dial diameter 540. The picture's top left corner is at (36,87).
constexpr float kCx = 367, kCy = 366, kLeft = 36, kTop = 87;
constexpr float kStart = -135, kSweep = 270;      // degrees, clockwise from 12 o'clock
constexpr float kTrackR = 237, kTrackW = 33;
constexpr float kSideR = 311, kSideW = 27, kSideHalf = 40.3f;
constexpr float kPi = 3.14159265f;

const Color kWhite(255, 255, 255, 255);
const Color kGrey(255, 150, 152, 155);

Color Rgb(uint32_t c, BYTE alpha = 255)
{
    return Color(alpha, static_cast<BYTE>(c >> 16), static_cast<BYTE>(c >> 8), static_cast<BYTE>(c));
}

// Black or white, whichever can be read on the colour.
Color Ink(Color c)
{
    return c.GetR() * 0.299f + c.GetG() * 0.587f + c.GetB() * 0.114f > 128 ? Color(255, 10, 12, 14) : kWhite;
}

PointF Polar(float deg, float r)
{
    const float a = deg * kPi / 180.0f;
    return {kCx + r * std::sin(a), kCy - r * std::cos(a)};
}

Color Mix(Color a, Color b, float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    auto m = [t](BYTE x, BYTE y) { return static_cast<BYTE>(x + (y - x) * t + 0.5f); };
    return Color(m(a.GetA(), b.GetA()), m(a.GetR(), b.GetR()), m(a.GetG(), b.GetG()), m(a.GetB(), b.GetB()));
}

struct Face {
    std::unique_ptr<FontFamily> family;
    int style = FontStyleRegular;
    float ascent = 0.8f;      // baseline below the layout origin, in ems
    float cap = 0.7f;         // height of "H" in ems

    void Load(std::initializer_list<std::pair<const wchar_t*, int>> names)
    {
        for (const auto& [name, st] : names) {
            auto f = std::make_unique<FontFamily>(name);
            if (f->GetLastStatus() == Ok && f->IsStyleAvailable(st)) {
                family = std::move(f);
                style = st;
                break;
            }
        }
        if (!family) {
            family.reset(FontFamily::GenericSansSerif()->Clone());
            style = FontStyleBold;
        }
        GraphicsPath p;
        p.AddString(L"H", -1, family.get(), style, 1000.0f, PointF(0, 0), StringFormat::GenericTypographic());
        RectF b;
        p.GetBounds(&b);
        ascent = (b.Y + b.Height) / 1000.0f;
        cap = b.Height / 1000.0f;
    }
};

enum class Align { Left, Center, Right };

struct Picture32 {
    std::unique_ptr<Bitmap> bmp;
    int w = 0, h = 0;
    void Make(int nw, int nh)
    {
        if (bmp && w == nw && h == nh)
            return;
        w = nw;
        h = nh;
        bmp = std::make_unique<Bitmap>(w, h, PixelFormat32bppPARGB);
    }
};

void Prepare(Graphics& g)
{
    g.SetSmoothingMode(SmoothingModeAntiAlias8x8);
    g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
    g.SetCompositingMode(CompositingModeSourceOver);
}

void AddRoundRect(GraphicsPath& p, float x, float y, float w, float h, float r)
{
    const float d = std::min({r * 2, w, h});
    p.AddArc(x, y, d, d, 180, 90);
    p.AddArc(x + w - d, y, d, d, 270, 90);
    p.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    p.AddArc(x, y + h - d, d, d, 90, 90);
    p.CloseFigure();
}

void FillRoundRect(Graphics& g, Color c, float x, float y, float w, float h, float r)
{
    GraphicsPath p;
    AddRoundRect(p, x, y, w, h, r);
    SolidBrush b(c);
    g.FillPath(&b, &p);
}

// y is the middle of the capital letters, so digits never move up and down.
float Text(Graphics& g, const Face& f, const std::wstring& s, float em, float x, float y, Color c,
           Align align, float max_w = 0)
{
    if (s.empty())
        return 0;
    // Winding: some fonts build a digit from overlapping shapes.
    GraphicsPath p(FillModeWinding);
    p.AddString(s.c_str(), -1, f.family.get(), f.style, em, PointF(0, 0), StringFormat::GenericTypographic());
    RectF b;
    p.GetBounds(&b);
    float k = 1;
    if (max_w > 0 && b.Width > max_w)
        k = max_w / b.Width;
    float dx = x - b.X * k;
    if (align == Align::Center)
        dx = x - (b.X + b.Width / 2) * k;
    else if (align == Align::Right)
        dx = x - (b.X + b.Width) * k;
    const float dy = y - (f.ascent - f.cap / 2) * em * k;
    Matrix m(k, 0, 0, k, dx, dy);
    p.Transform(&m);
    SolidBrush br(c);
    g.FillPath(&br, &p);
    return b.Width * k;
}

void Arc(Graphics& g, Color c, float r, float w, float from, float to)
{
    if (to - from < 0.05f)
        to = from + 0.05f;
    Pen pen(c, w);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    g.DrawArc(&pen, kCx - r, kCy - r, r * 2, r * 2, from - 90, to - from);
}

void CopyOut(Bitmap& bmp, int w, int h, Picture& out)
{
    out.w = w;
    out.h = h;
    out.rgba.resize(static_cast<size_t>(w) * h * 4);
    Rect rc(0, 0, w, h);
    BitmapData d{};
    if (bmp.LockBits(&rc, ImageLockModeRead, PixelFormat32bppPARGB, &d) != Ok) {
        std::fill(out.rgba.begin(), out.rgba.end(), uint8_t{0});
        return;
    }
    for (int y = 0; y < h; ++y) {
        const uint8_t* s = static_cast<const uint8_t*>(d.Scan0) + static_cast<ptrdiff_t>(y) * d.Stride;
        uint8_t* o = out.rgba.data() + static_cast<size_t>(y) * w * 4;
        for (int x = 0; x < w; ++x, s += 4, o += 4) {
            const uint32_t a = s[3];
            if (a == 0) {
                o[0] = o[1] = o[2] = o[3] = 0;
                continue;
            }
            auto un = [a](uint32_t v) { return static_cast<uint8_t>(std::min<uint32_t>(255, (v * 255 + a / 2) / a)); };
            o[0] = un(s[2]);
            o[1] = un(s[1]);
            o[2] = un(s[0]);
            o[3] = static_cast<uint8_t>(a);
        }
    }
    bmp.UnlockBits(&d);
}

void FuelIcon(Graphics& g, Color c)
{
    const float x = 151, y = 106;
    GraphicsPath body(FillModeAlternate);
    AddRoundRect(body, x, y, 21, 34, 4);
    AddRoundRect(body, x + 4, y + 4.5f, 13, 10, 1.5f);
    SolidBrush b(c);
    g.FillPath(&b, &body);
    Pen hose(c, 3.2f);
    hose.SetLineJoin(LineJoinRound);
    hose.SetStartCap(LineCapRound);
    hose.SetEndCap(LineCapRound);
    GraphicsPath p;
    p.AddLine(x + 21, y + 19, x + 23, y + 19);
    p.AddArc(x + 20.5f, y + 19, 6.0f, 6.0f, 270, 90);
    p.AddLine(x + 26.5f, y + 22, x + 26.5f, y + 26);
    p.AddArc(x + 26.5f, y + 24, 6.0f, 7.0f, 180, -180);
    p.AddLine(x + 32.5f, y + 27, x + 32.5f, y + 12);
    p.AddLine(x + 32.5f, y + 12, x + 27.5f, y + 5.5f);
    g.DrawPath(&hose, &p);
}

void EngineIcon(Graphics& g, Color c)
{
    const float x = 568, y = 125;
    SolidBrush b(c);
    auto rect = [&](float l, float t, float w, float h) { FillRoundRect(g, c, x + l, y + t, w, h, 1.2f); };
    rect(-7, -18, 14, 3.4f);
    rect(-1.7f, -16, 3.4f, 7);
    rect(-19, -7, 3.4f, 15);
    rect(-17, -1.2f, 6, 3.4f);
    const PointF pts[] = {{x - 12, y - 8}, {x - 7, y - 11}, {x + 8, y - 11}, {x + 13, y - 6},
                          {x + 19, y - 6}, {x + 19, y + 8}, {x + 13, y + 8}, {x + 8, y + 13},
                          {x - 5, y + 13}, {x - 12, y + 7}};
    g.FillPolygon(&b, pts, static_cast<INT>(std::size(pts)));
    Pen edge(c, 1.6f);
    edge.SetLineJoin(LineJoinRound);
    g.DrawPolygon(&edge, pts, static_cast<INT>(std::size(pts)));
}

} // namespace

struct Renderer::Impl {
    ULONG_PTR token = 0;
    Face big, label, mono;
    Picture32 base, work, panel, card, disc;
    float disc_r = 0;
    // What the cached background was made for.
    float base_dial = 0;
    int base_top = 0;
    float base_limiter = -1;
    bool base_miles = false;

    void DrawBase(float dial, int top, float limiter, bool miles)
    {
        base_dial = dial;
        base_top = top;
        base_limiter = limiter;
        base_miles = miles;
        Graphics g(base.bmp.get());
        g.Clear(Color(0, 0, 0, 0));
        Prepare(g);
        const float s = dial / 540.0f;
        g.ScaleTransform(s, s);
        g.TranslateTransform(-kLeft, -kTop);

        // Dial: translucent rim, darker track ring, dark face.
        {
            SolidBrush rim(Color(105, 6, 14, 18));
            g.FillEllipse(&rim, kCx - 270, kCy - 270, 540.0f, 540.0f);
            SolidBrush track(Color(150, 2, 7, 10));
            g.FillEllipse(&track, kCx - 254, kCy - 254, 508.0f, 508.0f);
            LinearGradientBrush face(PointF(0, kCy - 222), PointF(0, kCy + 222),
                                     Color(70, 14, 44, 54), Color(150, 3, 8, 11));
            face.SetWrapMode(WrapModeTileFlipXY);
            g.FillEllipse(&face, kCx - 221, kCy - 221, 442.0f, 442.0f);
        }

        // The part of the track past the limiter.
        if (limiter > 500.0f) {
            const float a = kStart + kSweep * std::min(1.0f, limiter / (top * 1000.0f));
            Pen red(Color(110, 225, 44, 40), kTrackW);
            const float end = kStart + kSweep;
            if (end - a > 1)
                g.DrawArc(&red, kCx - kTrackR, kCy - kTrackR, kTrackR * 2, kTrackR * 2, a - 90, end - a);
        }

        const int step = top > 12 ? 2 : 1;
        for (int k = 0; k <= top; k += step) {
            const float a = kStart + kSweep * k / top;
            const GraphicsState st = g.Save();
            g.TranslateTransform(kCx, kCy);
            g.RotateTransform(a);
            FillRoundRect(g, Color(245, 255, 255, 255), -4, -kTrackR - 10, 8, 20, 4);
            g.Restore(st);
            if (a > -92.0f) {
                const PointF c = Polar(a, 193);
                Text(g, label, std::to_wstring(k), 36, c.X, c.Y, Color(245, 255, 255, 255), Align::Center);
            }
        }

        // "x1000 RPM" on a curve, at the low end of the scale.
        {
            const std::wstring txt = L"x1000 RPM";
            const float em = 25, r = 198;
            const StringFormat* fmt = StringFormat::GenericTypographic();
            float total = 0;
            std::vector<float> adv;
            Gdiplus::Font gf(label.family.get(), em, label.style, UnitPixel);
            for (wchar_t ch : txt) {
                RectF b;
                g.MeasureString(&ch, 1, &gf, PointF(0, 0), fmt, &b);
                const float w = ch == L' ' ? em * 0.26f : b.Width + 0.6f;
                adv.push_back(w);
                total += w;
            }
            const float deg_per_unit = 180.0f / (kPi * r);
            float a = -120.0f + total * deg_per_unit / 2;
            for (size_t i = 0; i < txt.size(); ++i) {
                const float mid = a - adv[i] * deg_per_unit / 2;
                a -= adv[i] * deg_per_unit;
                if (txt[i] == L' ')
                    continue;
                const PointF c = Polar(mid, r);
                const GraphicsState st = g.Save();
                g.TranslateTransform(c.X, c.Y);
                g.RotateTransform(mid + 180);
                // Lowercase x sits on the same baseline because Text() aligns by capitals.
                Text(g, label, std::wstring(1, txt[i]), em, 0, 0, kGrey, Align::Center);
                g.Restore(st);
            }
        }

        Text(g, big, miles ? L"MPH" : L"KM/H", 36, kCx, 471, kGrey, Align::Center);
        FillRoundRect(g, Color(120, 0, 0, 0), kCx - 102, 537, 204, 42, 21);

        // Empty side arcs.
        Arc(g, Color(95, 4, 10, 13), kSideR, kSideW, -90 - kSideHalf, -90 + kSideHalf);
        Arc(g, Color(95, 4, 10, 13), kSideR, kSideW, 90 - kSideHalf, 90 + kSideHalf);
    }
};

Renderer::Renderer() : p_(std::make_unique<Impl>())
{
    GdiplusStartupInput in;
    GdiplusStartup(&p_->token, &in, nullptr);
    p_->big.Load({{L"Segoe UI Variable Display", FontStyleBold},
                  {L"Segoe UI", FontStyleBold}});
    p_->label.Load({{L"Segoe UI Variable Display Semib", FontStyleRegular},
                    {L"Segoe UI Semibold", FontStyleRegular},
                    {L"Segoe UI", FontStyleRegular}});
    p_->mono.Load({{L"Cascadia Mono", FontStyleBold},
                   {L"Cascadia Mono SemiBold", FontStyleRegular},
                   {L"Consolas", FontStyleBold}});
}

Renderer::~Renderer()
{
    const ULONG_PTR token = p_->token;
    p_.reset();
    if (token)
        GdiplusShutdown(token);
}

void Renderer::Gauge(const GaugeState& s, float dial, Picture& out)
{
    Impl& d = *p_;
    dial = std::clamp(dial, 60.0f, 800.0f);
    const int w = static_cast<int>(std::ceil(dial * kWide)), h = static_cast<int>(std::ceil(dial * kTall));
    const int top = DialTop(s.limiter);
    if (d.base.w != w || d.base.h != h || d.base_dial != dial || d.base_top != top ||
        d.base_limiter != s.limiter || d.base_miles != s.miles) {
        d.base.Make(w, h);
        d.work.Make(w, h);
        d.DrawBase(dial, top, s.limiter, s.miles);
    }

    Graphics g(d.work.bmp.get());
    g.SetCompositingMode(CompositingModeSourceCopy);
    g.DrawImage(d.base.bmp.get(), 0, 0, w, h);
    Prepare(g);
    const float k = dial / 540.0f;
    g.ScaleTransform(k, k);
    g.TranslateTransform(-kLeft, -kTop);

    const Color red(255, 255, 64, 56), amber(255, 255, 178, 44), main = Rgb(s.color);

    // Revs
    const float rpm = std::clamp(s.rpm, 0.0f, top * 1000.0f);
    if (rpm > 40) {
        Color c = main;
        if (s.limiter > 500)
            c = Mix(main, red, (rpm / s.limiter - 0.88f) / 0.08f);
        Arc(g, c, kTrackR, kTrackW, kStart, kStart + kSweep * rpm / (top * 1000.0f));
    }

    // Fuel (left) and engine health (right), filled from the bottom
    auto level = [main](float v, float low, float mid, Color r, Color a) {
        return v < low ? r : v < mid ? a : main;
    };
    const Color fuel_c = s.fuel < 0 ? Rgb(s.color, 110) : level(s.fuel, 0.10f, 0.20f, red, amber);
    const Color eng_c = s.health < 0 ? Rgb(s.color, 110) : level(s.health, 0.25f, 0.50f, red, amber);
    if (s.fuel > 0.005f)
        Arc(g, fuel_c, kSideR, kSideW, -90 - kSideHalf,
            -90 - kSideHalf + 2 * kSideHalf * std::min(1.0f, s.fuel));
    if (s.health > 0.005f)
        Arc(g, eng_c, kSideR, kSideW, 90 + kSideHalf - 2 * kSideHalf * std::min(1.0f, s.health),
            90 + kSideHalf);
    FuelIcon(g, fuel_c);
    EngineIcon(g, eng_c);

    // Gear
    const bool reverse = s.gear == "R";
    SolidBrush disc(reverse ? red : main);
    g.FillEllipse(&disc, kCx - 30, 254.0f - 30, 60.0f, 60.0f);
    Text(g, d.big, std::wstring(s.gear.begin(), s.gear.end()), s.gear.size() > 1 ? 33.0f : 41.0f, kCx, 254,
         reverse ? kWhite : Ink(main), Align::Center);

    Text(g, d.big, std::to_wstring(std::max(0, s.speed)), 132, kCx, 367, kWhite, Align::Center, 226);

    // Odometer
    wchar_t odo[24];
    if (s.odo < 0)
        wcscpy_s(odo, L"------.-");
    else
        swprintf_s(odo, L"%06lld.%lld", s.odo / 10 % 1000000, s.odo % 10);
    Text(g, d.mono, odo, 30, kCx + 49, 558, kWhite, Align::Right);
    Text(g, d.big, s.miles ? L"MI" : L"KM", 22, kCx + 57, 558, kGrey, Align::Left);

    g.Flush(FlushIntentionSync);
    CopyOut(*d.work.bmp, w, h, out);
}

constexpr float kRowH = 36, kHead = 62, kFoot = 84;

static float PanelHeight(const PanelState& s) { return kHead + kRowH * s.rows.size() + kFoot; }

float Renderer::PanelScale(const PanelState& s, float scale)
{
    return std::min(std::clamp(scale, 0.5f, 2.0f), 1024.0f / PanelHeight(s));   // VISE takes pictures up to 1024 x 1024
}

void Renderer::ColorCard(uint32_t color, float scale, Picture& out)
{
    Impl& d = *p_;
    const int w = static_cast<int>(std::ceil(Wheel::w * scale)), h = static_cast<int>(std::ceil(Wheel::h * scale));
    d.card.Make(w, h);

    // The wheel itself, computed once per screen size.
    const float r = Wheel::r * scale;
    const int side = static_cast<int>(std::ceil(r)) * 2 + 2;
    if (d.disc_r != r) {
        d.disc_r = r;
        d.disc.Make(side, side);
        Rect rc(0, 0, side, side);
        BitmapData b{};
        if (d.disc.bmp->LockBits(&rc, ImageLockModeWrite, PixelFormat32bppPARGB, &b) == Ok) {
            for (int y = 0; y < side; ++y) {
                auto* o = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(b.Scan0) + static_cast<ptrdiff_t>(y) * b.Stride);
                for (int x = 0; x < side; ++x) {
                    const float dx = x + 0.5f - side / 2.0f, dy = y + 0.5f - side / 2.0f;
                    const float cover = std::clamp(r - std::hypot(dx, dy) + 0.5f, 0.0f, 1.0f);   // soft edge
                    const uint32_t c = Wheel::At(Wheel::cx + dx / scale, Wheel::cy + dy / scale);
                    auto m = [cover](uint32_t v) { return static_cast<uint32_t>(v * cover + 0.5f); };
                    o[x] = m(255) << 24 | m(c >> 16 & 255) << 16 | m(c >> 8 & 255) << 8 | m(c & 255);
                }
            }
            d.disc.bmp->UnlockBits(&b);
        }
    }

    Graphics g(d.card.bmp.get());
    g.Clear(Color(0, 0, 0, 0));
    Prepare(g);
    g.ScaleTransform(scale, scale);
    FillRoundRect(g, Color(228, 9, 15, 19), 0, 0, Wheel::w, Wheel::h, 18);
    Text(g, d.big, L"MÀU", 22, 24, 33, kWhite, Align::Left);
    g.ResetTransform();
    g.DrawImage(d.disc.bmp.get(), static_cast<INT>(std::lround(Wheel::cx * scale - side / 2.0f)),
                static_cast<INT>(std::lround(Wheel::cy * scale - side / 2.0f)), side, side);
    g.ScaleTransform(scale, scale);

    const Hsv c = ToHsv(color);
    const float x = Wheel::cx + std::cos(c.h / 57.29578f) * c.s * Wheel::r;
    const float y = Wheel::cy - std::sin(c.h / 57.29578f) * c.s * Wheel::r;
    SolidBrush fill(Rgb(color));
    g.FillEllipse(&fill, x - 10, y - 10, 20.0f, 20.0f);
    Pen dark(Color(150, 0, 0, 0), 5.0f), light(kWhite, 2.6f);
    g.DrawEllipse(&dark, x - 10, y - 10, 20.0f, 20.0f);
    g.DrawEllipse(&light, x - 10, y - 10, 20.0f, 20.0f);

    wchar_t t[48];
    swprintf_s(t, L"R %u    G %u    B %u", color >> 16 & 255, color >> 8 & 255, color & 255);
    Text(g, d.label, t, 15, Wheel::w / 2, 286, Color(235, 255, 255, 255), Align::Center, Wheel::w - 30);
    g.Flush(FlushIntentionSync);
    CopyOut(*d.card.bmp, w, h, out);
}

void Renderer::Pointer(float scale, Picture& out)
{
    const int w = static_cast<int>(std::ceil(20 * scale)), h = static_cast<int>(std::ceil(28 * scale));
    Bitmap b(w, h, PixelFormat32bppPARGB);
    Graphics g(&b);
    g.Clear(Color(0, 0, 0, 0));
    Prepare(g);
    g.ScaleTransform(scale, scale);
    const PointF p[] = {{1, 1}, {1, 21}, {6, 16.5f}, {9.5f, 25}, {13.5f, 23.3f}, {10, 15}, {17, 15}};
    SolidBrush fill(kWhite);
    Pen edge(Color(255, 10, 12, 14), 1.6f);
    edge.SetLineJoin(LineJoinRound);
    g.FillPolygon(&fill, p, 7);
    g.DrawPolygon(&edge, p, 7);
    g.Flush(FlushIntentionSync);
    CopyOut(b, w, h, out);
}

void Renderer::Panel(const PanelState& s, float scale, Picture& out)
{
    Impl& d = *p_;
    const float W = kPanelW, row_h = kRowH, head = kHead;
    const float H = PanelHeight(s);
    scale = PanelScale(s, scale);
    const int w = static_cast<int>(std::ceil(W * scale)), h = static_cast<int>(std::ceil(H * scale));
    d.panel.Make(w, h);
    Graphics g(d.panel.bmp.get());
    g.Clear(Color(0, 0, 0, 0));
    Prepare(g);
    g.ScaleTransform(scale, scale);

    FillRoundRect(g, Color(228, 9, 15, 19), 0, 0, W, H, 18);
    Text(g, d.big, s.title, 22, 24, 33, kWhite, Align::Left);
    Text(g, d.label, s.author, 13, W - 26, 34, Color(150, 150, 152, 155), Align::Right);
    for (size_t i = 0; i < s.rows.size(); ++i) {
        const float y = head + row_h * i, mid = y + row_h / 2 - 2;
        const bool on = static_cast<int>(i) == s.selected;
        if (on)
            FillRoundRect(g, kWhite, 12, y, W - 24, row_h - 4, 10);
        const Color c = on ? Color(255, 10, 14, 17) : Color(235, 255, 255, 255);
        Text(g, d.label, s.rows[i].label, 17, 26, mid, c, Align::Left);
        const float vw = Text(g, d.label, s.rows[i].value, 17, W - (on && s.rows[i].arrows ? 48.0f : 26.0f), mid,
                              on ? c : kGrey, Align::Right, 250);
        if (on && s.rows[i].arrows) {
            SolidBrush b(c);
            const float rx = W - 26, lx = W - 48 - vw - 14;
            const PointF r[] = {{rx - 7, mid - 6}, {rx, mid}, {rx - 7, mid + 6}};
            const PointF l[] = {{lx + 7, mid - 6}, {lx, mid}, {lx + 7, mid + 6}};
            g.FillPolygon(&b, r, 3);
            g.FillPolygon(&b, l, 3);
        }
    }
    const float y = head + row_h * s.rows.size();
    Text(g, d.label, s.info, 15, 26, y + 22, Color(235, 255, 255, 255), Align::Left, W - 52);
    Text(g, d.label, s.help, 14, 26, y + 52, kGrey, Align::Left, W - 52);
    g.Flush(FlushIntentionSync);
    CopyOut(*d.panel.bmp, w, h, out);
}
