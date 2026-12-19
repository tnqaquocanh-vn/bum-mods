// Loads VehicleHud.asi the way VISE does and plays a short drive through it.
// The game's own functions that the plugin calls are copied out of the real exe,
// so the plate, gear and limiter reading run the true machine code on made-up data.
// usage: test_host <plugin.asi> <game exe> <picture folder>
#define NOMINMAX
#define GDIPVER 0x0110
#include <windows.h>
#include <objidl.h>
#include <algorithm>
using std::max;
using std::min;
#include <gdiplus.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "vise_abi.h"
namespace fs = std::filesystem;

static int fails = 0;
#define CHECK(c, ...) do { const bool ok_ = (c); printf("%s  ", ok_ ? "ok  " : "FAIL"); printf(__VA_ARGS__); puts(""); fails += !ok_; } while (0)

// ------------------------------------------------------------ fake game
struct FakeCar {
    uint64_t id; std::string plate; uint64_t model; int pop; bool stolen;
    bool gone = false;
    float x = 0, speed = 0, rpm = 900; int engaged = 1; float fuel = 40, health = 1;
    uint8_t obj[0x200]{}, engine[0x120]{}, engines_part[0x200]{}, gearbox_part[0x200]{}, owner_part[0x40]{}, owner[0x40]{}, plate_holder[0x400]{};
};
static std::vector<FakeCar*> cars;
static FakeCar* seated = nullptr;
static bool cutscene = false, paused = false, plate_ready = true;
static uint8_t* image = nullptr;
static uint8_t font_meta[0x80], font_obj[0x20];
static uint16_t slots[64 * 0x40];
static uint64_t part_table[0x80];
static std::vector<uint8_t> part_mem[0x40];
static constexpr int kStride = 0x40;

template <class T> static void Put(void* p, size_t off, T v) { std::memcpy(static_cast<uint8_t*>(p) + off, &v, sizeof v); }

static void* __fastcall FakeResolve(const uint64_t* h)
{
    for (auto* c : cars) if (c->id == h[0]) return c->obj;
    return nullptr;
}
static bool __fastcall FakeIsVehicle(void*, uint32_t) { return true; }
static void* vtable[2] = {nullptr, reinterpret_cast<void*>(&FakeIsVehicle)};
static uint8_t* __fastcall FakePlateHolder(uint32_t index, void*) { return plate_ready ? cars[index]->plate_holder : nullptr; }

static void Jump(uint32_t rva, void* to)
{
    uint8_t* p = image + rva;
    p[0] = 0x48; p[1] = 0xB8; std::memcpy(p + 2, &to, 8); p[10] = 0xFF; p[11] = 0xE0;
}

static int PartSlot(uint32_t fn)   // "add ecx, imm8" inside the getter
{
    for (int i = 0; i < 0x40; ++i)
        if (image[fn + i] == 0x83 && image[fn + i + 1] == 0xC1) return image[fn + i + 2];
    return -1;
}

static void BuildImage(const char* exe)
{
    image = static_cast<uint8_t*>(VirtualAlloc(nullptr, 184995840, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    std::ifstream f(exe, std::ios::binary);
    std::vector<uint8_t> h(4096);
    f.read(reinterpret_cast<char*>(h.data()), 4096);
    uint32_t pe; std::memcpy(&pe, &h[0x3C], 4);
    uint16_t n, opt; std::memcpy(&n, &h[pe + 6], 2); std::memcpy(&opt, &h[pe + 20], 2);
    auto copy = [&](uint32_t rva, uint32_t len) {
        for (int i = 0; i < n; ++i) {
            uint32_t s[4]; std::memcpy(s, &h[pe + 24 + opt + i * 40 + 8], 16);
            if (rva >= s[1] && rva < s[1] + s[0]) { f.seekg(s[3] + rva - s[1]); f.read(reinterpret_cast<char*>(image + rva), len); }
        }
    };
    for (uint32_t r : {0xD35050u, 0x50572A0u, 0x5056860u, 0x4EC8C40u, 0x37D880u}) copy(r, 0x50);
    Jump(0x4372D0, reinterpret_cast<void*>(&FakeResolve));
    Jump(0x37DB60, reinterpret_cast<void*>(&FakePlateHolder));
    // 0x4FC0920 stays zero: calling it faults, which the plugin must survive.
    Put(image, 0xABBDFE4, static_cast<uint32_t>(kStride));
    Put(image, 0xABBDFF0, static_cast<void*>(slots));
    Put(image, 0xABBE000, static_cast<void*>(part_table));
    std::memset(slots, 0xFF, sizeof slots);
    Put(font_meta, 0x54, uint8_t{1});    // '0'
    Put(font_meta, 0x55, uint8_t{11});   // 'A'
    Put(font_meta, 0x57, uint8_t{37});   // ' '
    Put(font_obj, 0x10, static_cast<void*>(font_meta));
}

static void SetPlate(FakeCar& c, const std::string& p)
{
    c.plate = p;
    for (int i = 0; i < 8; ++i) {
        uint8_t g = 37;
        if (i < static_cast<int>(p.size())) g = p[i] == ' ' ? 37 : isdigit(p[i]) ? static_cast<uint8_t>(1 + p[i] - '0') : static_cast<uint8_t>(11 + p[i] - 'A');
        c.plate_holder[0x148 + 0x80 + i] = g;
    }
    Put(c.plate_holder, 0x148 + 0x88, static_cast<void*>(font_obj));
}

static void AddPart(FakeCar&, int index, uint32_t fn, const uint8_t* src, size_t size)
{
    const int slot = PartSlot(fn);
    // imul rax,[rcx+d] = 48 0F AF 81 d ; add rax,[rcx+d] = 48 03 81 d
    int imul_d = -1, add_d = -1;
    for (int i = 0; i < 0x50; ++i) {
        if (!std::memcmp(image + fn + i, "\x48\x0F\xAF\x81", 4)) std::memcpy(&imul_d, image + fn + i + 4, 4);
        if (!std::memcmp(image + fn + i, "\x48\x03\x81", 3)) std::memcpy(&add_d, image + fn + i + 3, 4);
    }
    auto& mem = part_mem[slot];
    if (mem.empty()) { mem.resize(size * 16); Put(part_table, imul_d, static_cast<uint64_t>(size)); Put(part_table, add_d, static_cast<void*>(mem.data())); }
    std::memcpy(mem.data() + size * index, src, size);
    slots[(index + 5) * kStride + slot] = static_cast<uint16_t>(index);
}

static void Sync(FakeCar& c, int index)
{
    Put(c.obj, 0, static_cast<void*>(vtable));
    Put(c.obj, 0x9C, static_cast<uint32_t>(0x40000 | (index + 5)));
    Put(c.engine, 0x34, c.rpm / 9.549297f);
    Put(c.engine, 0x74, 7600 / 9.549297f);
    Put(c.engines_part, 0xEC, uint32_t{1});
    Put(c.engines_part, 0xF0, static_cast<void*>(c.engine));
    Put(c.gearbox_part, 0x10 + 0xC4, c.engaged);
    Put(c.gearbox_part, 0x10 + 0xD4, 8);
    Put(c.gearbox_part, 0x10 + 0xE4, 0);   // reverse
    Put(c.gearbox_part, 0x10 + 0xE8, 1);   // first
    uint8_t* o = reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(c.owner) + 15) & ~uintptr_t{15});
    static uint8_t model_info[16][0x900];
    Put(model_info[index], 0x854, static_cast<uint32_t>(index));
    Put(o, 0x28, static_cast<void*>(model_info[index]));
    Put(c.owner_part, 8, static_cast<void*>(o));
    AddPart(c, index, 0x50572A0, c.engines_part, sizeof c.engines_part);
    AddPart(c, index, 0x5056860, c.gearbox_part, sizeof c.gearbox_part);
    AddPart(c, index, 0x4EC8C40, c.owner_part, sizeof c.owner_part);
}

// ------------------------------------------------------------ fake VISE
static vise::TickFn tick; static vise::HudFn hud; static vise::KeyFn key;
static std::string log_text;
struct Canvas { int w, h; std::vector<uint8_t> px; };
static std::map<uint32_t, Canvas> canvases;
static uint32_t next_canvas = 1; static int updates = 0;
struct Drawn { uint32_t id; float x, y, a; };
static std::vector<Drawn> drawn;

static uint64_t F(float a, float b = 0) { uint32_t x, y; std::memcpy(&x, &a, 4); std::memcpy(&y, &b, 4); return x | (uint64_t{y} << 32); }

static vise::Status __cdecl Invoke(void*, uint64_t h, vise::NativeCtx* c)
{
    auto& r = c->returns; r[0] = r[1] = 0;
    FakeCar* car = nullptr;
    for (auto* x : cars) if (x->id == c->args[0]) car = x;
    switch (h) {
    case 0x6471F11FF69D8A77: r[0] = 77; r[1] = 1; break;
    case 0x124601077D955A79: r[0] = seated != nullptr; break;
    case 0xE5D157829F6B52FE: r[0] = seated ? seated->id : 0; r[1] = 9; break;
    case 0xD1F0E9882BD42914: r[0] = car != nullptr && !car->gone; break;
    case 0x6C660BB25792A0F9: r[0] = F(car->x, 100); r[1] = F(5); break;
    case 0x5ACC207E04945AEF: r[0] = F(car->speed); break;
    case 0x6DEF2C9A2589560C: r[0] = car->model; break;
    case 0x492847A4521D779D: r[0] = car->pop; break;
    case 0x14E9193CDDCCA2CF: r[0] = car->stolen; break;
    case 0xBC4DDF7E6F240053: r[0] = F(car->health); break;
    case 0x9D3825FF88C2ACF0: *reinterpret_cast<float*>(c->args[2]) = 60; *reinterpret_cast<float*>(c->args[3]) = car->fuel; break;
    case 0xC69FD0AC27EBDCDC: r[0] = F(car->rpm); break;
    case 0x5729033625EDA6F2: r[0] = cutscene; break;
    case 0x720E1FEEB8C2F549: r[0] = paused ? 0x84 : 0x80; break;
    case 0x6F9A64F38E2B40A7: case 0x20D007B80AB8D37F: break;
    default: printf("unexpected native %llx\n", static_cast<unsigned long long>(h)); ++fails;
    }
    return 0;
}

static vise::Host MakeHost()
{
    vise::Host h{};
    h.size = sizeof h; h.abi_major = 1; h.abi_minor = 8;
    h.log = [](void*, int32_t, vise::Str s) { log_text.append(s.data, s.len) += '\n'; printf("      log: %.*s\n", (int)s.len, s.data); };
    h.register_tick = [](void*, vise::TickFn f, void*, vise::Handle* o) { tick = f; *o = {1, 1}; return 0; };
    h.unregister_tick = [](void*, vise::Handle) { tick = nullptr; return 0; };
    h.query_capability = [](void*, vise::Str, int32_t* o) { *o = 1; return 0; };
    h.invoke_native = &Invoke;
    h.target_image = [](void*, vise::TargetImage* t) { t->coff_timestamp = 0x6AF783D4; t->base = reinterpret_cast<uint64_t>(image); t->image_size = 184995840; return 0; };
    h.register_hud = [](void*, vise::HudFn f, void*, vise::Handle* o) { hud = f; *o = {2, 1}; return 0; };
    h.unregister_hud = [](void*, vise::Handle) { hud = nullptr; return 0; };
    h.register_key = [](void*, vise::KeyFn f, void*, vise::Handle* o) { key = f; *o = {3, 1}; return 0; };
    h.unregister_key = [](void*, vise::Handle) { key = nullptr; return 0; };
    return h;
}

// The plugin looks the bridge up in vise_core.dll; the build makes a one-function stand-in with this name.
static int __cdecl FakeBridge(void* out, uint32_t size)
{
    vise::UiBridge b{};
    b.size = sizeof b;
    b.create_canvas = [](void*, uint32_t w, uint32_t h) -> uint32_t { if (w > 1024 || h > 1024) return 0; canvases[next_canvas] = {(int)w, (int)h, {}}; return next_canvas++; };
    b.update_canvas = [](void*, uint32_t id, const uint8_t* p, size_t n, uint32_t stride) -> int {
        auto& c = canvases.at(id); if (stride != c.w * 4u || n != size_t(stride) * c.h) return 0; c.px.assign(p, p + n); ++updates; return 1; };
    b.draw_canvas = [](void*, uint32_t id, float x, float y, float, float, float, float, float, float a) -> int { drawn.push_back({id, x, y, a}); return 1; };
    b.destroy_canvas = [](void*, uint32_t id) { canvases.erase(id); };
    if (size < sizeof b) return 0;
    std::memcpy(out, &b, sizeof b);
    return 1;
}

static double worst_tick = 0, worst_hud = 0, sum_tick = 0; static int ticks = 0;
static double Ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

static void Run(int ms, FakeCar* driving = nullptr)
{
    const double end = Ms() + ms; double last = Ms();
    while (Ms() < end) {
        Sleep(16);
        const double now = Ms();
        if (driving) driving->x += driving->speed * static_cast<float>((now - last) / 1000);
        last = now;
        for (size_t i = 0; i < cars.size(); ++i) Sync(*cars[i], static_cast<int>(i));
        double t = Ms(); tick(nullptr, 0.016); t = Ms() - t; worst_tick = std::max(worst_tick, t); sum_tick += t; ++ticks;
        drawn.clear();
        vise::DrawApi d{sizeof d, nullptr, 3840, 2160};
        t = Ms(); hud(nullptr, &d); worst_hud = std::max(worst_hud, Ms() - t);
    }
}

// ---- stand-in for Windows' keyboard and mouse, and for a runner that reads them as Vodka does
static bool down_key[256]; static POINT mouse{960, 540}; static int mouse_sets = 0; static HWND game_window;
static SHORT WINAPI FakeKey(int vk) { return down_key[vk & 255] ? SHORT(0x8000) : 0; }
static BOOL WINAPI FakeGetPos(LPPOINT p) { *p = mouse; return TRUE; }
static BOOL WINAPI FakeSetPos(int x, int y) { mouse = {x, y}; ++mouse_sets; return TRUE; }
static HWND WINAPI FakeForeground() { return game_window; }
static BOOL WINAPI FakeCursorInfo(PCURSORINFO c) { c->flags = 0; c->hCursor = nullptr; return TRUE; }
static UINT WINAPI FakeRaw(HRAWINPUT, UINT, LPVOID data, PUINT, UINT)
{ auto* r = static_cast<RAWINPUT*>(data); *r = {}; r->header.dwType = RIM_TYPEMOUSE; r->data.mouse.lLastX = 7; r->data.mouse.usButtonFlags = 1; return sizeof(RAWINPUT); }
static void** Import(HMODULE m, const char* want)
{
    auto* b = reinterpret_cast<uint8_t*>(m); auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(b + reinterpret_cast<IMAGE_DOS_HEADER*>(b)->e_lfanew);
    auto* d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(b + nt->OptionalHeader.DataDirectory[1].VirtualAddress);
    for (; d->Name; ++d) { auto* n = reinterpret_cast<IMAGE_THUNK_DATA*>(b + d->OriginalFirstThunk); auto* s = reinterpret_cast<void**>(b + d->FirstThunk);
        for (; n->u1.AddressOfData; ++n, ++s) if (!IMAGE_SNAP_BY_ORDINAL(n->u1.Ordinal) && !strcmp(reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(b + n->u1.AddressOfData)->Name, want)) return s; }
    return nullptr;
}
static void Fake(HMODULE m, const char* name, void* f) { void** s = Import(m, name); if (!s) { printf("FAIL  import %s missing\n", name); return; } DWORD o; VirtualProtect(s, 8, PAGE_READWRITE, &o); *s = f; }
static int clicks_in_game = 0;
static LRESULT CALLBACK GameProc(HWND w, UINT m, WPARAM a, LPARAM b) { if (m == WM_LBUTTONDOWN) ++clicks_in_game; return DefWindowProcW(w, m, a, b); }
static LONG RawX() { RAWINPUT r; UINT n = sizeof r; GetRawInputData(nullptr, RID_INPUT, &r, &n, sizeof(RAWINPUTHEADER)); return r.data.mouse.lLastX; }

struct Line { std::string kind; double start = -1, driven = -1; double total() const { return start + driven; } };
static Line Odo(const fs::path& dir, const std::string& plate)
{
    std::ifstream f(dir / "VehicleHud_odo.txt"); std::string s; Line l;
    while (std::getline(f, s)) if (s.rfind(plate + ",", 0) == 0) {
        std::stringstream ss(s); std::string p, m, a, b; std::getline(ss, p, ','); std::getline(ss, m, ','); std::getline(ss, l.kind, ','); std::getline(ss, a, ','); std::getline(ss, b, ',');
        l.start = std::stod(a); l.driven = std::stod(b);
    }
    return l;
}

static void Shot(const std::string& path)
{
    using namespace Gdiplus;
    Bitmap b(1920, 1080, PixelFormat32bppARGB);   // half-size 4K screen
    {
        Graphics g(&b);
        LinearGradientBrush bg(PointF(0, 0), PointF(0, 1080), Color(255, 120, 170, 200), Color(255, 150, 138, 120));
        g.FillRectangle(&bg, 0, 0, 1920, 1080);
        SolidBrush map(Color(190, 30, 60, 60)); g.FillRectangle(&map, 42, 812, 300, 226);   // where the minimap is
        for (const auto& d : drawn) {
            auto& c = canvases.at(d.id);
            Bitmap p(c.w, c.h, PixelFormat32bppARGB);
            for (int y = 0; y < c.h; ++y) for (int x = 0; x < c.w; ++x) { const uint8_t* s = &c.px[(size_t(y) * c.w + x) * 4]; p.SetPixel(x, y, Color(s[3], s[0], s[1], s[2])); }
            g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
            g.DrawImage(&p, d.x / 2, d.y / 2, c.w / 2.0f, c.h / 2.0f);
        }
    }
    CLSID png; CLSIDFromString(L"{557CF406-1A04-11D3-9A73-0000F81EF32E}", &png);
    b.Save(fs::path(path).wstring().c_str(), &png, nullptr);
}

extern "C" __declspec(dllexport) int __cdecl host_bridge(void* o, uint32_t s) { return FakeBridge(o, s); }

int main(int argc, char** argv)
{
    if (argc < 4) return 2;
    setvbuf(stdout, nullptr, _IONBF, 0);
    ULONG_PTR token; Gdiplus::GdiplusStartupInput in; Gdiplus::GdiplusStartup(&token, &in, nullptr);
    const fs::path dir = fs::path(argv[3]) / "run";
    fs::remove_all(dir); fs::create_directories(dir);
    fs::copy_file(argv[1], dir / "VehicleHud.asi");
    CHECK(LoadLibraryW((fs::path(argv[3]) / "vise_core.dll").wstring().c_str()) != nullptr, "stand-in vise_core.dll loaded");
    BuildImage(argv[2]);
    const vise::Host host = MakeHost();

    static FakeCar a{101, "", 0x1111, 5, true}, b{102, "", 0x2222, 7, false}, c{103, "", 0x3333, 7, false}, d{104, "", 0x1111, 3, false};
    static FakeCar e{105, "", 0x5555, 8, true}, e_new{106, "", 0x5555, 8, false}, hot{107, "", 0x6666, 8, true};
    SetPlate(e, "STOLEN1"); SetPlate(e_new, "STOLEN1"); SetPlate(hot, "HOTCAR");
    SetPlate(a, "8KDV291"); SetPlate(b, "JASON 1"); SetPlate(c, "4LATE44"); SetPlate(d, "");
    cars = {&a, &b, &c, &d, &e, &e_new, &hot};

    HMODULE m = nullptr;
    auto load = [&] {
        m = LoadLibraryW((dir / "VehicleHud.asi").wstring().c_str());
        auto init = reinterpret_cast<vise::Status(__cdecl*)(const vise::Host*, vise::PluginInfo*)>(GetProcAddress(m, "vise_plugin_init"));
        vise::PluginInfo info{}; info.size = sizeof info;
        return init(&host, &info);
    };
    {
        WNDCLASSW wc{}; wc.lpfnWndProc = GameProc; wc.lpszClassName = L"FakeGame"; wc.hInstance = GetModuleHandleW(nullptr); RegisterClassW(&wc);
        game_window = CreateWindowExW(0, L"FakeGame", L"", WS_POPUP, 0, 0, 1920, 1080, nullptr, nullptr, wc.hInstance, nullptr);   // never shown
        const HMODULE exe = GetModuleHandleW(nullptr);
        Fake(exe, "GetAsyncKeyState", (void*)&FakeKey); Fake(exe, "GetCursorPos", (void*)&FakeGetPos); Fake(exe, "SetCursorPos", (void*)&FakeSetPos); Fake(exe, "GetRawInputData", (void*)&FakeRaw);
    }
    auto fake_plugin = [&] { Fake(m, "GetAsyncKeyState", (void*)&FakeKey); Fake(m, "GetCursorPos", (void*)&FakeGetPos); Fake(m, "GetForegroundWindow", (void*)&FakeForeground); Fake(m, "GetCursorInfo", (void*)&FakeCursorInfo); };
    auto unload = [&] { reinterpret_cast<void(__cdecl*)(const vise::Host*)>(GetProcAddress(m, "vise_plugin_shutdown"))(&host); FreeLibrary(m); canvases.clear(); };

    CHECK(load() == 0, "plugin starts");
    CHECK(fs::exists(dir / "VehicleHud.ini"), "ini written on first start");
    CHECK(log_text.find("not game build") == std::string::npos, "game functions recognised");
    Run(400);
    CHECK(drawn.empty(), "nothing on screen while on foot");

    puts("-- stolen car");
    seated = &a; a.speed = 50; a.rpm = 5200; a.engaged = 4;
    const float x0 = a.x;
    Run(3000, &a);
    CHECK(drawn.size() == 1 && drawn[0].a > 0.99f, "gauge on screen in the car");
    Shot(std::string(argv[3]) + "/game_npc.png");
    const double far1 = a.x - x0;
    a.speed = 0; a.rpm = 900; seated = nullptr;
    Run(500);
    CHECK(drawn.empty(), "gauge gone after getting out");
    Line la = Odo(dir, "8KDV291");
    CHECK(la.kind == "npc" && la.start > 800e3 && la.start < 190001e3, "npc car starts at a random %.0f km", la.start / 1000);
    CHECK(std::fabs(la.driven - far1) < 3, "drove %.1f m, odometer added %.1f m", far1, la.driven);

    puts("-- own car");
    seated = &b; b.speed = 30; b.rpm = 7500; b.engaged = 5; b.fuel = 4;
    Run(2500, &b);
    Shot(std::string(argv[3]) + "/game_own.png");
    b.x += 5000;   // teleport
    Run(300, &b);
    b.speed = 0; seated = nullptr; Run(400);
    Line lb = Odo(dir, "JASON 1");
    CHECK(lb.kind == "own" && lb.start == 0, "own car starts at 0");
    CHECK(lb.driven > 60 && lb.driven < 120, "teleport of 5 km not counted (%.0f m)", lb.driven);

    puts("-- back in the first car, then a game restart");
    seated = &a; a.speed = 20; float x1 = a.x; Run(1000, &a); a.speed = 0; Run(200, &a); seated = nullptr; Run(300);
    Line la2 = Odo(dir, "8KDV291");
    CHECK(std::fabs(la2.total() - la.total() - (a.x - x1)) < 3 && la2.start == la.start, "first car went on from its own number");
    unload();
    CHECK(load() == 0, "plugin starts again");
    seated = &a; a.speed = 20; x1 = a.x; Run(1000, &a); a.speed = 0; Run(200, &a); seated = nullptr; Run(300);
    Line la3 = Odo(dir, "8KDV291");
    CHECK(std::fabs(la3.total() - la2.total() - (a.x - x1)) < 3, "after the restart it went on from %.0f km", la2.total() / 1000);
    CHECK(Odo(dir, "JASON 1").total() == lb.total(), "the other car kept its number");

    puts("-- late stolen mark, new plate, blank plate, slow plate");
    seated = &c; c.speed = 10; Run(1800, &c);
    c.stolen = true; Run(1300, &c); seated = nullptr; Run(300);
    CHECK(Odo(dir, "4LATE44").kind == "npc", "late stolen mark turns the car into an npc car");
    seated = &b; Run(400); SetPlate(b, "VICE CT"); Run(1500); seated = nullptr; Run(300);
    CHECK(Odo(dir, "VICE CT").total() == lb.total() && Odo(dir, "VICE CT").kind == "own", "new plate keeps the mileage");
    seated = &d; Run(2500); seated = nullptr; Run(300);
    CHECK(Odo(dir, "NOPLATE").kind == "npc", "car without a plate works");

    puts("-- stolen car registered as the player's own");
    auto drive = [&](FakeCar& v, int ms) { seated = &v; v.speed = 20; Run(ms, &v); v.speed = 0; Run(200, &v); };
    auto out = [&] { seated = nullptr; Run(400); };
    drive(e, 2500); out(); const Line e1 = Odo(dir, "STOLEN1");
    CHECK(e1.kind == "npc" && e1.start > 0, "stolen: random %.0f km", e1.start / 1000);
    drive(e, 1200); e.stolen = false; Run(2500, &e); CHECK(Odo(dir, "STOLEN1").kind == "npc", "mark gone for a moment only: waits");
    Run(3500, &e); out(); const Line e2 = Odo(dir, "STOLEN1");
    CHECK(e2.kind == "own" && e2.start == e1.start && e2.driven > e1.driven, "registered while sitting in it: the player's, mileage goes on from %.1f km", e1.total() / 1000);
    e.gone = true; drive(e_new, 6000); out(); const Line e3 = Odo(dir, "STOLEN1");
    CHECK(e3.kind == "own" && e3.start == e1.start && e3.driven > e2.driven, "the copy the garage delivers goes on too");
    drive(hot, 2500); out(); const Line p1 = Odo(dir, "HOTCAR");
    SetPlate(hot, "BUM 001"); hot.stolen = false; drive(hot, 8000); out(); const Line p2 = Odo(dir, "BUM 001");
    CHECK(p2.kind == "own" && p2.start == p1.start && p2.driven > p1.driven, "new plate while the player was outside: same mileage, registered");
    { static FakeCar s{109, "", 0x7777, 8, true}, n{110, "", 0x7777, 8, false}, o{111, "", 0x7777, 8, false}; SetPlate(s, "TAKEN 7"); SetPlate(n, "MINE 77"); SetPlate(o, "OTHER 7"); cars.push_back(&s); cars.push_back(&n); cars.push_back(&o);
      for (int i = 0; i < (int)cars.size(); ++i) Sync(*cars[i], i);
      drive(s, 2500); out(); drive(o, 2500); out(); CHECK(Odo(dir, "OTHER 7").start == 0, "another car of the same model while the stolen one still stands there: its own number");
      drive(s, 1200); out(); s.gone = true; const Line s1 = Odo(dir, "TAKEN 7"); drive(n, 8000); out(); const Line n1 = Odo(dir, "MINE 77");
      CHECK(n1.kind == "own" && n1.start == s1.start && n1.driven > s1.driven, "new copy with a new plate: mileage goes on from %.1f km", s1.total() / 1000); }
    { static FakeCar l{112, "", 0x8888, 3, false}; SetPlate(l, "LATE 88"); cars.push_back(&l); for (int i = 0; i < (int)cars.size(); ++i) Sync(*cars[i], i);
      drive(l, 2000); l.pop = 8; Run(6000, &l); out(); CHECK(Odo(dir, "LATE 88").kind == "npc", "car from a car park without the mark yet is not taken for a registered one"); }

    puts("-- hidden in cutscene and pause");
    seated = &a; Run(600); CHECK(drawn.size() == 1, "gauge back");
    paused = true; Run(500); CHECK(drawn.empty(), "hidden while paused"); paused = false;
    cutscene = true; Run(600); CHECK(drawn.empty(), "hidden in a cutscene"); cutscene = false; Run(500);

    puts("-- settings panel");
    fake_plugin();
    auto press = [](uint32_t vk) { key(nullptr, vk, 1, 0); key(nullptr, vk, 0, 0); };
    auto ini = [&] { std::ifstream f(dir / "VehicleHud.ini"); std::stringstream s; s << f.rdbuf(); return s.str(); };
    auto has = [](int r, int g_, int b_) { auto& v = canvases.at(drawn[0].id); for (size_t i = 0; i + 3 < v.px.size(); i += 4) if (v.px[i + 3] == 255 && v.px[i] == r && v.px[i + 1] == g_ && v.px[i + 2] == b_) return true; return false; };
    auto only = [](int vk, bool d) { down_key[vk] = d; return GetAsyncKeyState(vk) < 0; };
    CHECK(only(VK_UP, true), "panel closed: the game gets the arrows"); only(VK_UP, false);
    press(VK_F3); Run(500);
    CHECK(drawn.size() == 4, "F3 opens panel, colour wheel and pointer (%zu pictures)", drawn.size());
    bool fits = true; for (auto& [id, c_] : canvases) fits &= c_.w <= 1024 && c_.h <= 1024;
    CHECK(fits, "all pictures within VISE's size limit on a 4K screen");
    CHECK(!only(VK_UP, true) && !only(VK_RETURN, true) && !only(VK_LBUTTON, true) && only('W', true), "panel open: arrows, Enter and click stay out of the game, W still drives");
    only(VK_UP, false); only(VK_RETURN, false); only(VK_LBUTTON, false); only('W', false);
    CHECK(RawX() == 0, "panel open: the mouse does not turn the camera");
    SendMessageW(game_window, WM_LBUTTONDOWN, 0, 0); CHECK(clicks_in_game == 0, "panel open: a click is not a click in the game");

    press(VK_DOWN); press(VK_RETURN); Run(1200);
    CHECK(ini().find("unit=mi\n") != std::string::npos, "down + Enter switches to miles, saved");
    press(VK_RETURN); Run(1000); CHECK(ini().find("unit=km\n") != std::string::npos, "Enter again: back to km");
    CHECK(Odo(dir, "8KDV291").total() == la3.total(), "switching units leaves the mileage alone");
    press(VK_RIGHT); press(VK_DOWN); press(VK_RIGHT); press(VK_RETURN); Run(1000);
    CHECK(ini().find("unit=mi\n") != std::string::npos && ini().find("size=195\n") != std::string::npos, "left/right change the number, Enter leaves it");
    press(VK_LEFT);

    // Panel at 3 % / 20 %, card 10 units to its right, wheel centre (118,160), radius 92; here 1 unit = k * 2 pixels of the 4K picture.
    auto& card = canvases.at(drawn[2].id); const float k = card.w / 236.0f;
    auto at = [&](float ux, float uy) { mouse = {LONG((drawn[2].x + ux * k) / 2 + 0.5f), LONG((drawn[2].y + uy * k) / 2 + 0.5f)}; };
    at(118, 160); Run(50); down_key[VK_LBUTTON] = true; Run(50);
    for (int i = 0; i <= 10; ++i) { at(118 + 14.f * i, 160); Run(30); }
    Run(120);
    CHECK(has(255, 0, 0), "dragging right past the edge: pure red, on the gauge while dragging");
    Shot(std::string(argv[3]) + "/game_panel.png");
    at(118 - 46, 160); Run(150); CHECK(!has(255, 0, 0), "colour follows the mouse");
    at(118, 30); down_key[VK_LBUTTON] = false; Run(50); at(300, 500); Run(1000);
    { int r, g_, b_; const std::string s = ini(); const size_t p = s.find("\ncolor="); sscanf_s(s.c_str() + p, "\ncolor=%d,%d,%d", &r, &g_, &b_); CHECK(std::abs(r - 128) < 6 && g_ > 250 && b_ > 250, "let go: colour stays and is saved (%d,%d,%d)", r, g_, b_); }
    down_key[VK_LBUTTON] = true; Run(60); at(118, 100); Run(100); down_key[VK_LBUTTON] = false; Run(900);
    CHECK(ini().find("color=128,255,255") != std::string::npos || ini().find("color=127,255,255") != std::string::npos || ini().find("color=129,255,255") != std::string::npos, "a press that starts outside the wheel does nothing");
    press(VK_RETURN); Run(900); CHECK(ini().find("color=255,255,255") != std::string::npos, "Enter on the colour row: white again");
    press(VK_LEFT); press(VK_RIGHT); press(VK_RIGHT); Run(900); CHECK(ini().find("color=255,21,0") != std::string::npos, "left/right on the colour row turn the hue");

    press(VK_DOWN); press(VK_RETURN); press(VK_RETURN); Run(400);
    Line kl = Odo(dir, "8KDV291");
    CHECK(kl.kind == "own" && kl.start == 0 && kl.driven == la3.driven, "marked as own: starts from 0, driven distance kept");
    press(VK_LEFT); Run(400); CHECK(Odo(dir, "8KDV291").kind == "own" && Odo(dir, "8KDV291").start == la.start, "marked as registered: the number it came with is back");
    press(VK_LEFT); Run(400);
    CHECK(Odo(dir, "8KDV291").start == la.start, "marked back as npc: same random number again");
    press(VK_DOWN); for (int i = 0; i < 5; ++i) press(VK_LEFT); Run(5300);
    CHECK(ini().find("npc_forget_hours=1\n") != std::string::npos, "forget row goes down to 1 hour");
    for (int i = 0; i < 5; ++i) press(VK_RIGHT);
    press(VK_DOWN); down_key[VK_RETURN] = true; GetAsyncKeyState(VK_RETURN); press(VK_RETURN); Run(400); CHECK(drawn.size() == 1, "Enter on the last row closes the panel");
    CHECK(GetAsyncKeyState(VK_RETURN) >= 0, "the Enter that closed it does not reach the game");
    down_key[VK_RETURN] = false; GetAsyncKeyState(VK_RETURN); CHECK(only(VK_RETURN, true), "the next Enter does"); only(VK_RETURN, false);
    CHECK(RawX() == 7, "the mouse turns the camera again"); SendMessageW(game_window, WM_LBUTTONDOWN, 0, 0); CHECK(clicks_in_game == 1, "clicks reach the game again");
    // A runner that pulls the pointer to the centre (NativeAim = 0)
    SetCursorPos(960, 540); press(VK_F3); Run(300); mouse = {500, 500}; mouse_sets = 0; POINT q; GetCursorPos(&q); SetCursorPos(960, 540);
    CHECK(q.x == 960 && mouse_sets == 0, "panel open: the pointer is not pulled back to the centre"); press(VK_F3); Run(300); CHECK(drawn.size() == 1, "F3 closes the panel");
    { std::ofstream(dir / "VehicleHud.ini") << "unit=km\nsize=300\nx=50\ncolor=0, 300,-4\n"; }
    Run(1600); CHECK(drawn.size() == 1 && drawn[0].x == 1920 && canvases.at(drawn[0].id).w > 700, "ini edited while playing is applied");
    { auto& v = canvases.at(drawn[0].id); bool ok = false; for (size_t i = 0; i + 3 < v.px.size(); i += 4) ok |= v.px[i + 3] == 255 && v.px[i] == 0 && v.px[i + 1] == 255 && v.px[i + 2] == 0; CHECK(ok, "colour typed in the ini is applied, out-of-range numbers are cut"); }

    puts("-- unused npc cars are dropped");
    unload();
    {
        std::ofstream f(dir / "VehicleHud_odo.txt", std::ios::app); const long long t = time(nullptr);
        f << "OLDNPC,0000000000000001,npc,5000.0,100.0," << t - 8 * 86400 << "\nNEWNPC,0000000000000002,npc,5000.0,100.0," << t - 6 * 86400
          << "\nOLDOWN,0000000000000003,own,0.0,100.0," << t - 400 * 86400 << "\nV10NPC,0000000000000004,npc,5000.0,100.0\n";
        for (int i = 0; i < 20000; ++i) f << "N" << i << ",0000000000000009,npc,5000.0,100.0," << t - 9 * 86400 << "\n";
        std::ofstream(dir / "VehicleHud.ini") << "npc_forget_hours=168\n";
    }
    { const double t = Ms(); CHECK(load() == 0, "starts"); printf("      start with 20 000 cars on file: %.0f ms\n", Ms() - t); }
    fake_plugin(); worst_tick = 0; Run(1500, &a); printf("      worst tick while they are dropped: %.3f ms\n", worst_tick);
    CHECK(Odo(dir, "OLDNPC").start < 0 && Odo(dir, "N5").start < 0, "npc cars unused for 8 days are gone");
    CHECK(Odo(dir, "NEWNPC").driven == 100 && Odo(dir, "V10NPC").driven == 100, "6 days and lines of the old version stay");
    CHECK(Odo(dir, "OLDOWN").driven == 100, "the player's own car stays for ever");
    CHECK(Odo(dir, "8KDV291").start == la.start, "the car being driven stays");

    puts("-- load");
    a.speed = 40; const int u0 = updates, t0 = ticks; const double s0 = sum_tick; worst_tick = worst_hud = 0;
    const double began = Ms(); for (int i = 0; i < 20; ++i) { a.rpm = 2000.f + i * 250; Run(100, &a); }
    printf("      tick %.3f ms average, %.3f worst; overlay %.3f worst; %.0f pictures/s\n", (sum_tick - s0) / (ticks - t0), worst_tick, worst_hud, (updates - u0) / (Ms() - began) * 1000);
    a.speed = 0; const int u1 = updates; a.rpm = 900; Run(700); const int u2 = updates; Run(500);
    CHECK(updates - u2 <= 2, "standing still draws nothing new (%d, settling took %d)", updates - u2, u2 - u1);

    unload();
    CHECK(Import(GetModuleHandleW(nullptr), "GetAsyncKeyState") && *Import(GetModuleHandleW(nullptr), "GetAsyncKeyState") == (void*)&FakeKey, "shutdown takes its hooks out again");
    CHECK(load() == 0, "third start");
    Run(200);
    printf("%s\n", fails ? "SOME CHECKS FAILED" : "ALL CHECKS PASSED");
    fflush(stdout);
    return fails;   // leaves without a shutdown call, as a closed game does
}
