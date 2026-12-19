// Runs BumHub.asi together with the real mods against a stand-in for VISE.
// usage: test_hub <folder for the run> <VehicleHud.asi> <CleanView.asi>   (BumHub.asi beside this program)
#define NOMINMAX
#include <windows.h>
#include <gdiplus.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>
#include "../CleanView-src/runner_table.h"
#include "../VehicleHud-src/vise_abi.h"
#include "bum_menu.h"
#include "hub_view.h"
#include <cmath>
namespace fs = std::filesystem;
static int failed = 0;
#define CHECK(c, ...) do { const bool ok_ = (c); failed += !ok_; printf(ok_ ? "ok    " : "FAIL  "); printf(__VA_ARGS__); puts(""); } while (0)

static float grade[9];
static int __cdecl Get(const char*, char* o, int cap) { return snprintf(o, cap, "{\"value\":\"off\"}"); }
static int __cdecl Set(const char*, const char*) { return 1; }
static void __cdecl SetGrade(const float* v, int n) { for (int i = 0; i < 9; ++i) grade[i] = i < n ? v[i] : 0; }
static int __cdecl Other() { return 0; }
extern "C" __declspec(dllexport) extern const RunnerTable table = {56, 3, &Get, &Set, &SetGrade, (void*)&Other, (void*)&Other, (void*)&Other};

struct Canvas { int w, h; std::vector<uint8_t> px; };
static std::map<uint32_t, Canvas> canvases; static uint32_t next_canvas = 1;
struct Drawn { uint32_t id; float x, y, a; }; static std::vector<Drawn> drawn;
static std::vector<vise::HudFn> huds; static std::vector<vise::KeyFn> keys; static std::vector<vise::TickFn> ticks; static std::string log_text;
extern "C" __declspec(dllexport) int __cdecl host_bridge(void* o, uint32_t s)
{
    vise::UiBridge b{}; b.size = sizeof b;
    b.create_canvas = [](void*, uint32_t w, uint32_t h) -> uint32_t { if (w > 1024 || h > 1024) return 0; canvases[next_canvas] = {(int)w, (int)h, {}}; return next_canvas++; };
    b.update_canvas = [](void*, uint32_t id, const uint8_t* p, size_t n, uint32_t) -> int { canvases.at(id).px.assign(p, p + n); return 1; };
    b.draw_canvas = [](void*, uint32_t id, float x, float y, float, float, float, float, float, float a) -> int { drawn.push_back({id, x, y, a}); return 1; };
    b.destroy_canvas = [](void*, uint32_t id) { canvases.erase(id); };
    memcpy(o, &b, std::min<size_t>(s, sizeof b)); return 1;
}
static double worst = 0;
static void Run(int ms)
{
    LARGE_INTEGER f, a, b; QueryPerformanceFrequency(&f);
    for (const uint64_t end = GetTickCount64() + ms; GetTickCount64() < end; Sleep(6)) {
        drawn.clear(); vise::DrawApi d{sizeof d, nullptr, 3840, 2160};
        QueryPerformanceCounter(&a); for (auto t : ticks) t(nullptr, 0.016); for (auto h : huds) h(nullptr, &d); QueryPerformanceCounter(&b);
        worst = std::max(worst, 1000.0 * (b.QuadPart - a.QuadPart) / f.QuadPart);
    }
}
static void Press(uint32_t vk, int n = 1) { while (n--) for (int down : {1, 0}) for (auto k : keys) k(nullptr, vk, down, 0); }
static std::string Text(const fs::path& p) { std::ifstream f(p); std::stringstream s; s << f.rdbuf(); return s.str(); }
static bool Has(const std::string& t, const char* w) { return t.find(w) != std::string::npos; }
static void Shot(const fs::path& path)
{
    using namespace Gdiplus; Bitmap b(2000, 1060, PixelFormat32bppARGB); { Graphics gr(&b); gr.Clear(Color(255, 70, 90, 100)); gr.TranslateTransform(-85, -457);
        for (auto& d : drawn) { auto& c = canvases.at(d.id); if (c.px.empty()) continue; Bitmap p(c.w, c.h, PixelFormat32bppARGB);
            for (int y = 0; y < c.h; ++y) for (int x = 0; x < c.w; ++x) { const uint8_t* s = &c.px[(size_t(y) * c.w + x) * 4]; p.SetPixel(x, y, Color(s[3], s[0], s[1], s[2])); }
            gr.DrawImage(&p, (INT)d.x, (INT)d.y, c.w, c.h); } }
    CLSID png; CLSIDFromString(L"{557CF406-1A04-11D3-9A73-0000F81EF32E}", &png); b.Save(path.wstring().c_str(), &png, nullptr);
}

int main(int argc, char** argv)
{
    if (argc < 4 || table.size != 56) return 2;
    ULONG_PTR tok; Gdiplus::GdiplusStartupInput in; Gdiplus::GdiplusStartup(&tok, &in, nullptr);
    const fs::path root = fs::path(argv[1]) / "hubrun", dir = root / "plugins";
    fs::remove_all(root); fs::create_directories(dir / "BumMenu"); fs::create_directories(root / "scripts");
    fs::copy_file("BumHub.asi", dir / "BumHub.asi"); fs::copy_file(argv[2], dir / "VehicleHud.asi"); fs::copy_file(argv[3], dir / "CleanView.asi");
    std::ofstream(root / "scripts" / "thoitiet.ini") << "; ghi chu cua nguoi choi\nrain = 0\nspeed = 1.5\nmode = sunny\nkhac = giu nguyen\n";
    std::ofstream(dir / "BumMenu" / "thoitiet.menu", std::ios::binary) << "title = THỜI TIẾT\nini = scripts/thoitiet.ini\nsection = TRỜI\nrow = rain | Mưa | bool\nhint = Bật mưa\nrow = speed | Tốc độ | num | 0 | 3 | 0.5 | x\nsection = KHÁC\nrow = mode | Kiểu | choice | sunny:Nắng | fog:Sương mù\nrow = hong | Hỏng | num | 5 | 1 | 1\n";
    std::ofstream(dir / "BumMenu" / "xau.menu") << "title = XAU\nini = ../../ngoai.ini\nrow = a | A | bool\n";
    LoadLibraryW(L"vise_core.dll");
    vise::Host h{}; h.size = sizeof h; h.abi_major = 1; h.abi_minor = 8;
    h.log = [](void*, int32_t, vise::Str s) { log_text.append(s.data, s.len); log_text += '\n'; printf("      log: %.*s\n", (int)s.len, s.data); };
    h.register_hud = [](void*, vise::HudFn f, void*, vise::Handle* o) -> vise::Status { huds.push_back(f); *o = {(uint32_t)huds.size(), 1}; return 0; };
    h.register_key = [](void*, vise::KeyFn f, void*, vise::Handle* o) -> vise::Status { keys.push_back(f); *o = {(uint32_t)keys.size(), 1}; return 0; };
    h.register_tick = [](void*, vise::TickFn f, void*, vise::Handle* o) -> vise::Status { ticks.push_back(f); *o = {(uint32_t)ticks.size(), 1}; return 0; };
    h.unregister_hud = h.unregister_key = h.unregister_tick = [](void*, vise::Handle) -> vise::Status { return 0; };
    h.query_capability = [](void*, vise::Str, int32_t* v) -> vise::Status { *v = 1; return 0; };
    h.invoke_native = [](void*, uint64_t n, vise::NativeCtx* c) -> vise::Status { if (n == 0x3D4E6E6637D30DF7) c->returns[0] = 12; else if (n != 0x47DC2440B1E9DDCE) return 1; return 0; };
    h.target_image = [](void*, vise::TargetImage*) -> vise::Status { return 1; };
    std::vector<HMODULE> mods;
    auto load = [&](const wchar_t* n) { const HMODULE m = LoadLibraryW((dir / n).c_str()); vise::PluginInfo i{}; mods.push_back(m); return m ? reinterpret_cast<vise::Status(__cdecl*)(const vise::Host*, vise::PluginInfo*)>(GetProcAddress(m, "vise_plugin_init"))(&h, &i) : -1; };

    CHECK(load(L"CleanView.asi") == 0 && load(L"VehicleHud.asi") == 0, "both mods start before the hub");
    Run(400); Press(VK_F3); Run(400); CHECK(drawn.size() >= 2, "no hub yet: the gauge still has its own panel"); 
    CHECK(load(L"BumHub.asi") == 0, "hub starts"); Run(1800);
    CHECK(Has(log_text, "[VehicleHud] settings are in") && Has(log_text, "[CleanView] settings are in"), "both mods moved in by themselves");
    CHECK(drawn.empty(), "the open panel of the gauge closed itself");
    CHECK(Has(log_text, ".menu file could not be used"), "a .menu that points outside the game folder is refused");

    puts("-- list"); Press(VK_F2); Run(300); CHECK(drawn.empty(), "F2 does nothing any more");
    Press(VK_F3); Run(600); CHECK(drawn.size() >= 2, "F3 opens the panel (%zu pictures)", drawn.size()); Shot(fs::path(argv[1]) / "hub_home.png");
    bool fits = true; for (auto& [id, c] : canvases) fits &= c.w <= 1024 && c.h <= 1024; CHECK(fits, "all pictures within VISE's size limit on a 4K screen");
    // order: Đồ họa trong, Đồng hồ xe, THỜI TIẾT
    puts("-- graphics page"); Press(VK_RETURN); const float before = grade[6]; Press(VK_DOWN); Press(VK_RIGHT, 2); Run(900);
    CHECK(grade[6] < before - 0.05f && Has(Text(dir / "CleanView.ini"), "yellow=70"), "arrows change it at once, saved (%.2f -> %.2f)", before, grade[6]); Shot(fs::path(argv[1]) / "hub_clean.png");
    Press(VK_RETURN); Run(700); CHECK(Has(Text(dir / "CleanView.ini"), "yellow=70"), "Enter leaves numbers alone");
    Press(VK_UP); Press(VK_RETURN); Run(900); CHECK(Has(Text(dir / "CleanView.ini"), "on=0"), "Enter flips a switch"); Press(VK_RETURN); Press(VK_BACK); Run(200);
    puts("-- gauge page"); Press(VK_DOWN); Press(VK_RETURN); Press(VK_DOWN); Press(VK_RETURN); Run(1000); CHECK(Has(Text(dir / "VehicleHud.ini"), "unit=mi"), "Enter switches km and miles");
    const size_t plain = drawn.size(); Press(VK_DOWN, 5); Run(400); CHECK(drawn.size() == plain + 1, "colour row: wheel beside the panel"); Shot(fs::path(argv[1]) / "hub_gauge.png");
    Press(VK_DOWN, 2); Press(VK_RIGHT, 9); Run(900); CHECK(Has(Text(dir / "VehicleHud.ini"), "npc_forget_hours=0") && drawn.size() == plain, "last row, wheel gone");
    Press(VK_BACK); Press(VK_DOWN); Run(300); Shot(fs::path(argv[1]) / "hub_script.png");
    puts("-- script page"); const fs::path si = root / "scripts" / "thoitiet.ini";
    Press(VK_RETURN); Press(VK_RETURN); Press(VK_DOWN); Press(VK_RIGHT, 9); Press(VK_DOWN); Press(VK_RIGHT); Run(900);
    const std::string t = Text(si); CHECK(Has(t, "rain = 1\n") && Has(t, "speed = 3.0\n") && Has(t, "mode = fog\n") && Has(t, "khac = giu nguyen") && Has(t, "; ghi chu"), "values written into the script's ini, the rest untouched");
    Press(VK_F3); Run(400); CHECK(drawn.empty(), "F3 closes it from any page");
    Press(VK_F3); Run(300); Press(VK_F4); Run(400); CHECK(drawn.empty(), "another menu's key closes it");
    Press(VK_UP); Press(VK_RIGHT); Run(700); CHECK(Text(si) == t, "closed: keys do nothing");
    puts("-- mouse"); {
        HubView v; v.mods = {L"a", L"b"}; v.side = false; for (int i = 0; i < 9; ++i) { HubItem it{i < 3 ? L"X" : i < 6 ? L"Y" : L"Z", L"l", L"v", L""}; if (i == 2) it.fill = 0.5f; if (i == 0) it.on = 1; v.items.push_back(it); }
        using H = HubHit; auto hit = [&](float x, float y) { return hub_view::Hit(v, x, y); };
        CHECK(hit(60, 100).what == H::Mod && hit(60, 140).index == 1 && hit(60, 200).what == H::None, "list of mods");
        CHECK(hit(300, 140).what == H::Row && hit(300, 140).index == 0 && hit(300, 100).what == H::None, "rows, group titles are not rows");
        CHECK(hit(220 + 480, 160).what == H::More && hit(220 + 250, 160).what == H::Less, "left and right of a choice");
        const H s = hit(220 + 270 + 59, 194); CHECK(s.what == H::Slider && s.index == 2 && std::fabs(s.at - 0.5f) < 0.01f, "slider under the mouse");
        v.row = 8; CHECK(hit(300, 400).index == 8, "scrolled: last row at the bottom"); }
    worst = 0; Press(VK_F3); Run(1500); printf("      worst frame with the panel open: %.3f ms\n", worst); Press(VK_F3); Run(300);
    for (size_t i : {0u, 1u, 2u}) { huds.clear(); keys.clear(); ticks.clear(); reinterpret_cast<void(__cdecl*)(const vise::Host*)>(GetProcAddress(mods[i], "vise_plugin_shutdown"))(&h); FreeLibrary(mods[i]); }
    CHECK(true, "all three shut down");
    puts(failed ? "FAILED" : "ALL CHECKS PASSED"); return failed;
}
