// Writes PNG pictures of the gauge and the panel, to look at without the game.
#define NOMINMAX
#define GDIPVER 0x0110
#include <windows.h>
#include <objidl.h>
#include <algorithm>
using std::max;
using std::min;
#include <gdiplus.h>
#include <chrono>
#include <cstdio>

#include "render.h"

using namespace Gdiplus;

static void Blend(Bitmap& to, const Picture& p, int ox, int oy)
{
    for (int y = 0; y < p.h; ++y)
        for (int x = 0; x < p.w; ++x) {
            const uint8_t* s = &p.rgba[(static_cast<size_t>(y) * p.w + x) * 4];
            Color c;
            if (to.GetPixel(ox + x, oy + y, &c) != Ok)
                continue;
            auto m = [a = s[3]](int b, int f) { return static_cast<BYTE>((f * a + b * (255 - a)) / 255); };
            to.SetPixel(ox + x, oy + y, Color(255, m(c.GetR(), s[0]), m(c.GetG(), s[1]), m(c.GetB(), s[2])));
        }
}

static void Save(Bitmap& b, const wchar_t* path)
{
    CLSID png;
    CLSIDFromString(L"{557CF406-1A04-11D3-9A73-0000F81EF32E}", &png);
    wprintf(L"%s: %d\n", path, b.Save(path, &png, nullptr));
}

int wmain(int argc, wchar_t** argv)
{
    const std::wstring dir = argc > 1 ? argv[1] : L".";
    Renderer r;
    Picture p;

    GaugeState a{30, 4300, 9700, "2", 1.0f, 1.0f, 7683, true};
    r.Gauge(a, 540, p);
    {
        Bitmap b(737, 715, PixelFormat32bppARGB);
        Graphics g(&b);
        LinearGradientBrush bg(PointF(0, 0), PointF(0, 715), Color(255, 20, 170, 200), Color(255, 20, 18, 18));
        g.FillRectangle(&bg, 0, 0, 737, 715);
        Blend(b, p, 36, 87);
        Save(b, (dir + L"\\sample.png").c_str());
    }
    // Real sizes: 1080p and 4K, over a bright and a dark background.
    {
        Bitmap b(1500, 900, PixelFormat32bppARGB);
        Graphics g(&b);
        SolidBrush light(Color(255, 196, 182, 160)), dark(Color(255, 30, 34, 40));
        g.FillRectangle(&light, 0, 0, 750, 900);
        g.FillRectangle(&dark, 750, 0, 750, 900);
        const GaugeState v[] = {{0, 0, 7000, "N", 0.08f, 0.9f, -1, false},
                                {188, 7300, 7600, "5", 0.45f, 0.2f, 1234567, false},
                                {12, 1800, 6500, "R", 0.7f, 0.45f, 842109, false},
                                {64, 3100, 0, "10", -1, -1, 5, true}};
        for (int i = 0; i < 4; ++i) {
            r.Gauge(v[i], 190, p);
            Blend(b, p, 20 + i * 370, 20);
            r.Gauge(v[i], 380, p);
            if (i == 1 || i == 2)
                Blend(b, p, i == 1 ? 120 : 900, 360);
        }
        Save(b, (dir + L"\\sizes.png").c_str());
    }
    {
        PanelState s;
        s.title = L"ĐỒNG HỒ XE";
        s.author = L"Mod phát triển bởi Bum";
        s.rows = {{L"Hiển thị đồng hồ", L"Bật"}, {L"Đơn vị", L"Kilomet (km/h)"}, {L"Kích thước", L"190"},
                  {L"Vị trí ngang", L"18.4%"}, {L"Vị trí dọc", L"96.5%"}, {L"Độ đậm", L"100%"},
                  {L"Màu", L"Enter: về trắng"},
                  {L"Loại xe đang lái", L"Xe cướp / xe NPC"}, {L"Tự xóa xe NPC không đi lại", L"Sau 7 ngày"}, {L"Xong", L"Enter", false}};
        s.selected = 6;
        s.info = L"Biển số 8KDV291   ·   ODO 84 210.9 km";
        s.help = L"↑ ↓  chọn     ← →  chỉnh     Enter  bật / tắt     Chuột  kéo màu     F3  đóng";
        r.Panel(s, 1.4f, p);
        Picture card, arrow;
        r.ColorCard(0x00DCFF, 1.4f, card);
        r.Pointer(1.4f, arrow);
        Bitmap b(p.w + card.w + 54, p.h + 40, PixelFormat32bppARGB);
        Graphics g(&b);
        g.Clear(Color(255, 150, 140, 125));
        Blend(b, p, 20, 20);
        Blend(b, card, p.w + 34, 20);
        Blend(b, arrow, p.w + 80, 190);
        Save(b, (dir + L"\\panel.png").c_str());
    }
    {
        Bitmap b(256, 256, PixelFormat32bppARGB);
        GaugeState i{88, 5200, 8000, "3", 0.8f, 1.0f, 7683, false};
        r.Gauge(i, 208, p);
        Graphics g(&b);
        g.Clear(Color(0, 0, 0, 0));
        for (int y = 0; y < p.h; ++y)
            for (int x = 0; x < p.w; ++x) {
                const uint8_t* q = &p.rgba[(static_cast<size_t>(y) * p.w + x) * 4];
                b.SetPixel((256 - p.w) / 2 + x, (256 - p.h) / 2 + y, Color(q[3], q[0], q[1], q[2]));
            }
        Save(b, (dir + L"\\icon.png").c_str());
    }
    {
        Bitmap b(1500, 330, PixelFormat32bppARGB);
        Graphics g(&b);
        g.Clear(Color(255, 70, 76, 84));
        const uint32_t c[] = {0x00DCFF, 0xFF2D95, 0x39FF6A, 0x141E78};
        for (int i = 0; i < 4; ++i) {
            GaugeState v{88, 5200, 8000, "3", 0.8f, i == 2 ? 0.2f : 1.0f, 7683, false, c[i]};
            r.Gauge(v, 280, p);
            Blend(b, p, 15 + i * 370, 20);
        }
        Save(b, (dir + L"\\colors.png").c_str());
    }
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 200; ++i) {
        a.rpm = 1000.0f + i * 20;
        a.speed = i;
        r.Gauge(a, 380, p);
    }
    wprintf(L"draw: %.2f ms each\n",
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 200);
}
