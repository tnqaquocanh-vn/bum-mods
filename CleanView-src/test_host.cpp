// Runs CleanView.asi against a stand-in for Vodka and VISE. Usage: test_host.exe CleanView.asi <folder> <larp_vi.exe>
#define NOMINMAX
#include <windows.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>
#include "../VehicleHud-src/vise_abi.h"
#include "runner_table.h"
namespace fs = std::filesystem;

static int failed = 0;
#define CHECK(c, ...) do { const bool ok_ = (c); if (!ok_) ++failed; printf(ok_ ? "ok    " : "FAIL  "); printf(__VA_ARGS__); puts(""); } while (0)

// ---- Vodka: options kept as text, the grade as nine numbers
static bool loaded = false; static int refuse = 0;
static std::map<std::string, std::string> opt{{"vignette", "default"}, {"dark_edges", "default"}, {"aim_vignette", "default"}};
static float grade[9]; static int grade_calls = 0, sets = 0;
static int __cdecl Get(const char* k, char* out, int cap)
{
    if (!loaded || !opt.contains(k)) return -1;
    const std::string j = std::string("{\"key\":\"") + k + "\",\"page\":\"picture\",\"value\":\"" + opt[k] + "\",\"choices\":[\"off\",\"on\"],\"env\":false}";
    if ((int)j.size() + 1 > cap) return -3;
    memcpy(out, j.c_str(), j.size() + 1); return (int)j.size();
}
static int __cdecl Set(const char* k, const char* v)
{
    if (!loaded) return -1; if (refuse) return refuse; if (!opt.contains(k)) return 0;
    if (strcmp(v, "off") && strcmp(v, "on") && strcmp(v, "default")) return 0;
    opt[k] = v; ++sets; return 1;
}
static void __cdecl SetGrade(const float* v, int n) { ++grade_calls; for (int i = 0; i < 9; ++i) grade[i] = v && i < n ? v[i] : 0; }
static int __cdecl Other() { return 0; }
extern "C" __declspec(dllexport) extern const RunnerTable table = {56, 3, &Get, &Set, &SetGrade, (void*)&Other, (void*)&Other, (void*)&Other};

// ---- VISE
struct Canvas { int w, h; std::vector<uint8_t> px; };
static std::map<uint32_t, Canvas> canvases; static uint32_t next_canvas = 1;
struct Drawn { uint32_t id; float x, y, a; }; static std::vector<Drawn> drawn;
static vise::HudFn hud; static vise::KeyFn key; static vise::TickFn tick; static int hour = -1, natives = 0; static std::string log_text;
static int FakeBridge(void* o, uint32_t s)
{
    vise::UiBridge b{}; b.size = sizeof b;
    b.create_canvas = [](void*, uint32_t w, uint32_t h) -> uint32_t { if (w > 1024 || h > 1024) return 0; canvases[next_canvas] = {(int)w, (int)h, {}}; return next_canvas++; };
    b.update_canvas = [](void*, uint32_t id, const uint8_t* p, size_t n, uint32_t) -> int { canvases.at(id).px.assign(p, p + n); return 1; };
    b.draw_canvas = [](void*, uint32_t id, float x, float y, float, float, float, float, float, float a) -> int { drawn.push_back({id, x, y, a}); return 1; };
    b.destroy_canvas = [](void*, uint32_t id) { canvases.erase(id); };
    memcpy(o, &b, std::min<size_t>(s, sizeof b)); return 1;
}
extern "C" __declspec(dllexport) int __cdecl host_bridge(void* o, uint32_t s) { return FakeBridge(o, s); }
static double worst = 0;
static void Run(int ms)
{
    LARGE_INTEGER f, a, b; QueryPerformanceFrequency(&f);
    for (const uint64_t end = GetTickCount64() + ms; GetTickCount64() < end; Sleep(8)) {
        drawn.clear(); vise::DrawApi d{sizeof d, nullptr, 3840, 2160};
        QueryPerformanceCounter(&a); if (tick) tick(nullptr, 0.016); if (hud) hud(nullptr, &d); QueryPerformanceCounter(&b);
        worst = std::max(worst, 1000.0 * (b.QuadPart - a.QuadPart) / f.QuadPart);
    }
}
static void Press(uint32_t vk, int times = 1) { while (times--) { key(nullptr, vk, 1, 0); key(nullptr, vk, 0, 0); } }
static bool Near(float a, float b) { return std::fabs(a - b) < 0.002f; }
static std::string Text(const fs::path& p) { std::ifstream f(p); std::stringstream s; s << f.rdbuf(); return s.str(); }
static bool Has(const std::string& t, const char* w) { return t.find(w) != std::string::npos; }
static void Shot(const fs::path& path)
{
    using namespace Gdiplus; Bitmap b(960, 760, PixelFormat32bppARGB);
    { Graphics gr(&b); gr.Clear(Color(255, 130, 145, 150)); for (auto& d : drawn) { auto& c = canvases.at(d.id); Bitmap p(c.w, c.h, PixelFormat32bppARGB);
        for (int y = 0; y < c.h; ++y) for (int x = 0; x < c.w; ++x) { const uint8_t* s = &c.px[(size_t(y) * c.w + x) * 4]; p.SetPixel(x, y, Color(s[3], s[0], s[1], s[2])); }
        gr.DrawImage(&p, 20, 20, c.w * 0.9f > 920 ? 920 : c.w * 9 / 10, c.h * 0.9f > 720 ? 720 : c.h * 9 / 10); } }
    CLSID png; CLSIDFromString(L"{557CF406-1A04-11D3-9A73-0000F81EF32E}", &png); b.Save(path.wstring().c_str(), &png, nullptr);
}

int main(int argc, char** argv)
{
    if (argc < 4) return 2;
    ULONG_PTR tok; Gdiplus::GdiplusStartupInput in; Gdiplus::GdiplusStartup(&tok, &in, nullptr);
    if (table.size != 56) return 3;

    puts("-- the real runner");
    if (const HMODULE real = LoadLibraryExA(argv[3], nullptr, DONT_RESOLVE_DLL_REFERENCES)) {   // mapped, never run
        const RunnerTable* t = nullptr; const int n = FindRunnerTable(real, &t);
        CHECK(n == 1 && t->size == 56 && t->version == 3, "larp_vi.exe has exactly one table (%d), at +%llx", n, t ? (uint64_t)t - (uint64_t)real : 0);
        FreeLibrary(real);
    } else CHECK(false, "larp_vi.exe could not be mapped, error %lu", GetLastError());

    const fs::path dir = fs::path(argv[2]) / "run" / "plugins", logs = fs::path(argv[2]) / ".." / "logs";
    fs::remove_all(dir); fs::create_directories(dir); fs::create_directories(logs); fs::remove(logs / "ng_g6tr_gfx.txt");
    fs::copy_file(argv[1], dir / "CleanView.asi");
    LoadLibraryW(L"vise_core.dll");
    vise::Host host{}; host.size = sizeof host; host.abi_major = 1; host.abi_minor = 8;
    host.log = [](void*, int32_t, vise::Str s) { log_text.append(s.data, s.len); log_text += '\n'; printf("      log: %.*s\n", (int)s.len, s.data); };
    host.register_hud = [](void*, vise::HudFn f, void*, vise::Handle* h) -> vise::Status { hud = f; *h = {1, 1}; return 0; };
    host.register_key = [](void*, vise::KeyFn f, void*, vise::Handle* h) -> vise::Status { key = f; *h = {2, 1}; return 0; };
    host.register_tick = [](void*, vise::TickFn f, void*, vise::Handle* h) -> vise::Status { tick = f; *h = {3, 1}; return 0; };
    host.unregister_tick = [](void*, vise::Handle) -> vise::Status { tick = nullptr; return 0; };
    host.query_capability = [](void*, vise::Str, int32_t* v) -> vise::Status { *v = natives; return 0; };
    host.invoke_native = [](void*, uint64_t h, vise::NativeCtx* c) -> vise::Status { if (h == 0x3D4E6E6637D30DF7) c->returns[0] = (uint32_t)hour; else if (h == 0x47DC2440B1E9DDCE) c->returns[0] = 0; else return 1; return 0; };
    host.unregister_hud = [](void*, vise::Handle) -> vise::Status { hud = nullptr; return 0; };
    host.unregister_key = [](void*, vise::Handle) -> vise::Status { key = nullptr; return 0; };
    HMODULE m = nullptr;
    auto load = [&] { m = LoadLibraryW((dir / "CleanView.asi").wstring().c_str()); vise::PluginInfo i{};
        return m ? reinterpret_cast<vise::Status(__cdecl*)(const vise::Host*, vise::PluginInfo*)>(GetProcAddress(m, "vise_plugin_init"))(&host, &i) : -1; };
    auto unload = [&] { reinterpret_cast<void(__cdecl*)(const vise::Host*)>(GetProcAddress(m, "vise_plugin_shutdown"))(&host); FreeLibrary(m); canvases.clear(); };
    auto ini = [&] { return Text(dir / "CleanView.ini"); };

    puts("-- first start");
    CHECK(load() == 0, "plugin starts"); Run(700);
    CHECK(sets == 0 && Has(ini(), "effects_done=0"), "Vodka's options not loaded yet: waits");
    CHECK(std::all_of(grade, grade + 9, [](float v) { return v == 0; }), "game time not known yet: the game's own colours");
    natives = 1; hour = 12; Run(1500);
    CHECK(Near(grade[6], -0.36f) && Near(grade[1], 0.15f) && Near(grade[5], 0.2f) && Near(grade[7], 0.0432f) && grade[8] == 0, "noon: temperature %.2f gain %.2f vibrance %.2f tint %.3f", grade[6], grade[1], grade[5], grade[7]);
    {   // the runner's own formula on grey and coloured pixels (ng_grade)
        auto ss = [](float a, float b, float x) { x = std::clamp((x - a) / (b - a), 0.0f, 1.0f); return x * x * (3 - 2 * x); };
        auto apply = [&](float* c) { const float W[3] = {0.2126f, 0.7152f, 0.0722f}; float L = 0;
            for (int i = 0; i < 3; ++i) { c[i] += grade[0] * 0.25f; c[i] = (c[i] - 0.5f) * (1 + grade[1]) + 0.5f; }
            for (int i = 0; i < 3; ++i) L += std::clamp(c[i], 0.0f, 1.0f) * W[i];
            for (int i = 0; i < 3; ++i) c[i] += grade[2] * 0.25f * (1 - ss(0, 0.5f, L)) + grade[3] * 0.25f * ss(0.5f, 1, L);
            L = 0; for (int i = 0; i < 3; ++i) L += c[i] * W[i];
            for (int i = 0; i < 3; ++i) c[i] = L + (c[i] - L) * (1 + grade[4]);
            const float m = std::max({c[0], c[1], c[2]}) - std::min({c[0], c[1], c[2]});
            for (int i = 0; i < 3; ++i) c[i] = L + (c[i] - L) * (1 + grade[5] * (1 - std::clamp(m, 0.0f, 1.0f)));
            c[0] += grade[6] * 0.08f + grade[7] * 0.03f; c[1] -= grade[7] * 0.06f; c[2] += -grade[6] * 0.08f + grade[7] * 0.03f; };
        auto luma = [](const float* c) { return c[0] * 0.2126f + c[1] * 0.7152f + c[2] * 0.0722f; };
        auto sweep = [&](const char* when) { float low = 1, last = -1, black[3]{}; bool up = true;
            for (int i = 0; i <= 100; ++i) { float c[3] = {i / 100.0f, i / 100.0f, i / 100.0f}; apply(c); low = std::min(low, luma(c) - i / 100.0f); up = up && luma(c) >= last - 0.0005f; last = luma(c); }
            apply(black); CHECK(low > -0.012f && up, "%s: no grey gets darker (worst %+.3f), order of greys kept", when, low);
            return black[2] - black[0]; };
        const float blue_day = sweep("noon"); CHECK(blue_day < 0.065f, "noon: blue in pure black %.3f (was 0.100)", blue_day);
        hour = 22; Run(1600); CHECK(grade[6] != -0.36f, "night comes gradually: temperature %.2f on the way", grade[6]); Run(1900);
        CHECK(grade[6] == 0 && grade[7] == 0 && Near(grade[1], 0.55f) && Near(grade[0], 1.1f / 1.55f) && Near(grade[3], -1), "night: no blue added, gain %.2f", 1 + grade[1]);
        const float blue_night = sweep("night"); CHECK(std::fabs(blue_night) < 0.001f, "night: black stays black");
        float road[3] = {35 / 255.0f, 28 / 255.0f, 35 / 255.0f}; apply(road); CHECK(road[0] > 0.19f && road[2] < 0.22f, "the road from the player's screen: 35/28/35 -> %.0f/%.0f/%.0f (1.0.0 made it 18/20/41)", road[0] * 255, road[1] * 255, road[2] * 255);
        hour = 12; Run(3600);
    }
    loaded = true; Run(1600);
    CHECK(opt["vignette"] == "off" && opt["dark_edges"] == "off" && opt["aim_vignette"] == "off" && sets == 3, "corners, bands and aim darkening switched off, once each");
    CHECK(Has(ini(), "effects_done=1"), "remembered"); CHECK(drawn.empty(), "nothing on screen while the panel is closed");

    puts("-- panel");
    Press(VK_F2); Run(500); CHECK(drawn.size() == 1 && canvases.at(drawn[0].id).h <= 1024, "F2 opens the panel"); Shot(fs::path(argv[2]) / "panel_first.png");
    Press(VK_DOWN); Press(VK_RIGHT, 4); Run(300); CHECK(Near(grade[6], -0.48f), "less yellow: at once");
    Press(VK_RIGHT, 20); Run(300); CHECK(Near(grade[6], -0.6f), "stops at 100 %%");
    Press(VK_LEFT, 40); Run(300); CHECK(grade[6] == 0 && grade[7] == 0, "0 %%: the game's own yellow");
    Press(VK_RIGHT, 12); Press(VK_UP); Press(VK_RETURN); Run(300);
    CHECK(std::all_of(grade, grade + 9, [](float v) { return v == 0; }), "colour off: the game's own picture");
    Press(VK_RETURN); Run(300); CHECK(Near(grade[6], -0.36f), "on again");
    Press(VK_DOWN, 5); Press(VK_RETURN); Run(400); CHECK(opt["vignette"] == "on", "corners can be brought back");
    Run(1300); CHECK(opt["vignette"] == "on", "and stay so: not switched off behind the player's back");
    Press(VK_RETURN); Run(400); CHECK(opt["vignette"] == "off", "and off again");
    Press(VK_F3); Run(400); CHECK(drawn.empty(), "another mod's key closes this panel");
    const float before = grade[6]; Press(VK_DOWN, 1); Press(VK_RIGHT, 3); Run(300); CHECK(grade[6] == before, "closed panel ignores the arrows");
    Press(VK_F2); Press(VK_DOWN, 3); Press(VK_RETURN); Run(400); CHECK(drawn.empty(), "Enter on the last row closes it");
    Run(600); CHECK(Has(ini(), "yellow=60") && Has(ini(), "night=55") && Has(ini(), "on=1"), "saved");

    puts("-- together with NG Trainer (F4) and the ini file");
    std::ofstream(logs / "ng_g6tr_gfx.txt") << "brightness 0.1\ncontrast 0\nshadows 0\nhighlights 0\nsaturation 0.2\nvibrance 0\ntemperature 0.1\ntint 0\nvignette 0\nnr 4\n";
    Run(900); CHECK(Near(grade[0], 0.1f + 0.3f / 1.15f) && Near(grade[4], 0.2f) && Near(grade[6], -0.26f), "what the player set in F4 is kept, ours is added");
    const float zero[9]{}; SetGrade(zero, 9); Run(700); CHECK(Near(grade[6], -0.26f), "comes back when the trainer sets its own");
    Sleep(20); std::ofstream(dir / "CleanView.ini") << "[CleanView]\non=1\nyellow=250\nclear=abc\nnight=40\ncolour=0\neffects_done=1\n"; Run(900);
    CHECK(Near(grade[6], -0.5f) && Near(grade[5], 0) && Near(grade[1], 0.15f), "ini edited while playing is applied, odd numbers are cut");
    Sleep(20); std::ofstream(dir / "CleanView.ini") << "[CleanView]\non=1\nyellow=0\nclear=0\ncolour=0\neffects_done=1\n"; Run(900);
    CHECK(Near(grade[6], -0.26f) && Near(grade[1], 0.15f) && Near(grade[5], 0.2f), "settings of 1.0.0 move to the new standard");
    unload(); CHECK(Near(grade[6], 0.1f) && grade[1] == 0, "shutdown leaves only the trainer's colour");

    puts("-- second start");
    const int s0 = sets; CHECK(load() == 0, "starts"); Run(1200); CHECK(sets == s0, "options already off: nothing is written"); worst = 0; grade_calls = 0; Run(2000);
    printf("      overlay %.4f ms worst, %d grade calls in 2 s\n", worst, grade_calls); unload();
    fs::remove(dir / "CleanView.ini"); opt = {{"vignette", "default"}, {"dark_edges", "default"}, {"aim_vignette", "default"}}; refuse = -2;
    load(); Run(1800); CHECK(Has(log_text, "refused, code -2") && Has(ini(), "effects_done=1"), "options fixed from outside: said in the log, no endless tries"); unload();
    puts(failed ? "FAILED" : "ALL CHECKS PASSED");
    return failed;
}
