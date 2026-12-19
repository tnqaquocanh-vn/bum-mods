// CleanView: takes the dark corners, the dark bands and the yellow cast out of the picture. VISE plugin (.asi).
//
// Corners, bands, aim darkening: the runner can leave them out of the game's own shaders; this
// switches those options (kept in Vodka's settings.ini, used from the next start).
// Yellow cast, brightness, colour: the runner's colour grade, at once, by the time of day in the
// game (see Mix). No game file is touched.
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>

#include "../BumHub-src/bum_menu.h"
#include "../VehicleHud-src/input.h"
#include "../VehicleHud-src/render.h"
#include "../VehicleHud-src/vise_abi.h"
#include "runner_table.h"

namespace {

struct Settings {
    bool on = true;
    int yellow = 60;        // how much of the yellow cast to take out by day, 0..100
    int clear = 50;         // brighter by day, 0..100
    int night = 55;         // brighter in the dark, 0..100
    int colour = 40;        // weak colours made stronger, 0..100
    bool effects_done = false;   // the three options were switched off once; after that they are the player's
    int menu_key = VK_F2;
};

struct Effect { const char* key; const wchar_t* label; };
constexpr Effect kEffects[3] = {
    {"vignette", L"Viền tối ở góc"},
    {"dark_edges", L"Dải tối trên dưới"},
    {"aim_vignette", L"Tối khi ngắm / chạy nhanh"},
};
enum State { Unknown, Kept, Removed };

struct Shared {
    const vise::Host* host = nullptr;
    vise::Handle hud{}, key{}, tick{};
    std::atomic<int> minute{-1};   // time of day in the game, -1 = not known yet
    const RunnerTable* runner = nullptr;
    std::wstring dir;
    std::mutex lock;
    Settings settings;
    bool dirty = false;
    bool panel_open = false;
    int row = 0;
    State effect[3]{}, at_start[3]{};
    int ask[3]{};             // the player wants it: 1 removed, -1 kept
    Picture pic;
    uint32_t pic_gen = 0;
    std::atomic<float> view_h{0};
    HANDLE stop = nullptr, wake = nullptr;
    bum::Link link;                  // the common F3 panel; when it is there, this mod shows none of its own
    std::thread* worker = nullptr;   // never destroyed, so closing the game without a shutdown call is fine
} g;

void Log(int level, const std::string& s)
{
    const std::string t = "[CleanView] " + s;
    g.host->log(g.host->ctx, level, {t.data(), t.size()});
}

// ---------------------------------------------------------------- ini

std::string ToIni(const Settings& s)
{
    char b[1600];
    snprintf(b, sizeof b,
             "; CleanView - bỏ viền tối, dải tối và lớp ám vàng, mod phát triển bởi Bum.\n"
             "; Trong game bấm F%d để mở bảng chỉnh. Lưu file này lúc đang chơi là áp dụng ngay.\n"
             "[CleanView]\n"
             "; 1 = chỉnh màu, 0 = trả lại màu gốc của game\n"
             "on=%d\n"
             "; bớt ám vàng, 0 đến 100 (chỉ ban ngày, trời tối tự tắt để không bị ngả xanh)\n"
             "yellow=%d\n"
             "; sáng thêm ban ngày, 0 đến 100\n"
             "clear=%d\n"
             "; sáng thêm khi trời tối, 0 đến 100\n"
             "night=%d\n"
             "; màu tươi, 0 đến 100\n"
             "colour=%d\n"
             "; phím mở bảng: F1 đến F24\n"
             "menu_key=F%d\n"
             "; 1 = đã tắt viền tối và dải tối trong cài đặt Vodka một lần (sau đó bật tắt trong bảng)\n"
             "effects_done=%d\n",
             s.menu_key - VK_F1 + 1, s.on, s.yellow, s.clear, s.night, s.colour, s.menu_key - VK_F1 + 1, s.effects_done);
    return b;
}

Settings FromIni(std::istream& in)
{
    Settings s;
    std::string line;
    bool night = false;
    while (std::getline(in, line)) {
        char k[32], v[32];
        if (line[0] == ';' || sscanf_s(line.c_str(), " %31[a-z_] = %31s", k, 32u, v, 32u) != 2)
            continue;
        const std::string key = k;
        int n = 0;
        if (key == "menu_key") {
            if ((v[0] == 'F' || v[0] == 'f') && sscanf_s(v + 1, "%d", &n) == 1 && n >= 1 && n <= 24)
                s.menu_key = VK_F1 + n - 1;
            continue;
        }
        if (sscanf_s(v, "%d", &n) != 1)
            continue;
        if (key == "on") s.on = n != 0;
        else if (key == "yellow") s.yellow = std::clamp(n, 0, 100);
        else if (key == "clear") s.clear = std::clamp(n, 0, 100);
        else if (key == "night") s.night = std::clamp(n, 0, 100), night = true;
        else if (key == "colour") s.colour = std::clamp(n, 0, 100);
        else if (key == "effects_done") s.effects_done = n != 0;
    }
    if (!night) {   // written by 1.0.0, where the numbers meant something else (and made dark scenes darker)
        const Settings fresh;
        s.yellow = fresh.yellow, s.clear = fresh.clear, s.colour = fresh.colour;
    }
    return s;
}

FILETIME FileTime(const std::wstring& path)
{
    WIN32_FILE_ATTRIBUTE_DATA a{};
    GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a);
    return a.ftLastWriteTime;
}

// ---------------------------------------------------------------- the runner

// brightness, contrast, shadows, highlights, saturation, vibrance, temperature, tint, vignette: -1..1
struct Grade { float v[9]{}; };

// What the player set in NG Trainer (F4). The runner has one grade for everybody, so ours is added to it.
Grade TrainerGrade(const std::wstring& path)
{
    static const char* const names[9] = {"brightness", "contrast", "shadows", "highlights", "saturation",
                                         "vibrance", "temperature", "tint", "vignette"};
    Grade g9;
    std::ifstream in(path);
    std::string k;
    float v;
    bool percent = false;
    while (in >> k >> v)
        for (int i = 0; i < 9; ++i)
            if (k == names[i] && std::isfinite(v)) {
                g9.v[i] = v;
                percent |= std::fabs(v) > 1;
            }
    if (percent)
        for (float& x : g9.v)
            x /= 100;
    return g9;
}

// 1 by day, 0 in the dark, in between at dawn and dusk.
float Daylight(int minute)
{
    const float h = minute / 60.0f;
    const float x = std::clamp(std::min((h - 5.5f) / 2.0f, (19.0f - h) / 2.0f), 0.0f, 1.0f);
    return x * x * (3 - 2 * x);
}

// The runner ADDS temperature to the picture: in a dark scene that is blue light over everything,
// so it is used by day only. Contrast alone turns around mid grey and crushes the dark half; with
// brightness = 2k / (1 + k) beside it, it becomes a plain gain of 1 + k: black stays black and
// nothing gets darker. Highlights are taken down again so that bright places do not burn out.
Grade Mix(const Settings& s, Grade g9, float day)
{
    if (s.on) {
        const float y = s.yellow * 0.006f * day;
        const float k = s.clear * 0.003f * day + s.night * 0.01f * (1 - day);
        g9.v[0] += 2 * k / (1 + k);
        g9.v[1] += k;
        g9.v[3] -= std::min(3 * k, 1.0f);
        g9.v[5] += s.colour * 0.005f;
        g9.v[6] -= y;
        g9.v[7] += y * 0.12f;      // less yellow alone leaves a trace of green
    }
    for (float& x : g9.v)
        x = std::clamp(x, -1.0f, 1.0f);
    return g9;
}

State ReadEffect(const char* key)
{
    char b[4096];
    const int n = g.runner->setting_get(key, b, sizeof b);
    if (n <= 0)
        return Unknown;
    const char* v = std::strstr(b, "\"value\":\"");
    return !v ? Unknown : std::strncmp(v + 9, "off\"", 4) == 0 ? Removed : Kept;
}

// ---------------------------------------------------------------- panel

enum Row { RowOn, RowYellow, RowClear, RowNight, RowColour, RowEffect, RowDone = RowEffect + 3, RowCount };

// d: -1, +1, or 0 = Enter. Under the lock.
void Change(int row, int d, bool first)
{
    Settings& s = g.settings;
    auto step = [d](int& v) { v = std::clamp(v + 5 * d, 0, 100); };
    if (row == RowOn) {
        s.on = !s.on;
    } else if (row == RowYellow) {
        step(s.yellow);
    } else if (row == RowClear) {
        step(s.clear);
    } else if (row == RowNight) {
        step(s.night);
    } else if (row == RowColour) {
        step(s.colour);
    } else if (first && row < RowDone) {
        const int i = row - RowEffect;
        if (g.effect[i] != Unknown)
            g.ask[i] = g.effect[i] == Removed ? -1 : 1;
    }
    g.dirty = true;
}

void __cdecl OnKey(void*, uint32_t vk, int32_t down, uint32_t mods)
{
    if (!down || g.link.connected())
        return;
    {
        std::lock_guard l(g.lock);
        const bool first = !(mods & 8);   // 8 = key held down
        auto open = [](bool on) { g.panel_open = on; input::Hold(on); };
        if (static_cast<int>(vk) == g.settings.menu_key) {
            if (first)
                open(!g.panel_open);
            SetEvent(g.wake);
            return;
        }
        if (!g.panel_open)
            return;
        if (vk >= VK_F1 && vk <= VK_F12)      // another mod's menu: make room, or the arrows move both
            return open(false);
        if (vk == VK_UP)
            g.row = (g.row + RowCount - 1) % RowCount;
        else if (vk == VK_DOWN)
            g.row = (g.row + 1) % RowCount;
        const bool enter = vk == VK_RETURN && first;
        const int d = vk == VK_LEFT ? -1 : vk == VK_RIGHT ? 1 : 0;
        if (enter && g.row == RowDone)
            open(false);
        else if (d || enter)
            Change(g.row, d, first);
    }
    SetEvent(g.wake);
}

PanelState MakePanel()   // under the lock
{
    const Settings& s = g.settings;
    auto pc = [](int v) { return std::to_wstring(v) + L"%"; };
    PanelState p;
    p.title = L"ĐỒ HỌA TRONG";
    p.author = L"Mod phát triển bởi Bum";
    p.selected = g.row;
    p.rows = {{L"Chỉnh màu", !g.runner ? L"Bản Vodka này không hỗ trợ" : s.on ? L"Bật" : L"Tắt (màu gốc)"},
              {L"Bớt ám vàng (ban ngày)", pc(s.yellow)},
              {L"Sáng ban ngày", pc(s.clear)},
              {L"Sáng khi trời tối", pc(s.night)},
              {L"Màu tươi", pc(s.colour)}};
    bool restart = false;
    for (int i = 0; i < 3; ++i) {
        const bool later = g.effect[i] != g.at_start[i];
        restart |= later;
        p.rows.push_back({kEffects[i].label, g.effect[i] == Unknown   ? L"Không đọc được"
                                             : g.effect[i] == Removed ? (later ? L"Đã bỏ *" : L"Đã bỏ")
                                                                      : (later ? L"Giữ như gốc *" : L"Giữ như gốc")});
    }
    p.rows.push_back({L"Xong", L"Enter", false});
    p.info = restart ? L"* Tắt game rồi mở lại để thấy thay đổi" : L"Chỉnh màu thấy ngay, viền và dải tối cần mở lại game";
    p.help = L"↑ ↓  chọn     ← →  chỉnh     Enter  bật / tắt     F" + std::to_wstring(s.menu_key - VK_F1 + 1) + L"  đóng";
    return p;
}

// ---------------------------------------------------------------- the common panel

struct HubRow { bum::RowKind kind; const wchar_t *section, *label, *hint; };
constexpr wchar_t kLook[] = L"MÀU VÀ ĐỘ SÁNG", kDark[] = L"BỎ HIỆU ỨNG TỐI";
constexpr HubRow kHub[] = {   // in the order of enum Row
    {bum::Switch, kLook, L"Chỉnh màu", L"Tắt để xem lại màu gốc của game"},
    {bum::Number, kLook, L"Bớt ám vàng", L"Chỉ áp dụng ban ngày, trời tối tự tắt để không bị ngả xanh"},
    {bum::Number, kLook, L"Sáng ban ngày", L"Tăng sáng khi trời sáng, màu đen vẫn đen"},
    {bum::Number, kLook, L"Sáng khi trời tối", L"Tăng sáng lúc chiều tối và ban đêm"},
    {bum::Number, kLook, L"Màu tươi", L"Làm cây, trời và ánh đèn đậm màu hơn"},
    {bum::Switch, kDark, L"Bỏ viền tối ở góc", L"Bỏ bốn góc tối quanh màn hình, cần mở lại game"},
    {bum::Switch, kDark, L"Bỏ dải tối trên dưới", L"Bỏ phần tối dần ở mép trên và mép dưới, cần mở lại game"},
    {bum::Switch, kDark, L"Bỏ tối khi ngắm", L"Bỏ phần tối khi ngắm súng hoặc chạy nhanh, cần mở lại game"},
};

int* Slider(int i)                  // under the lock
{
    Settings& s = g.settings;
    return i == RowYellow ? &s.yellow : i == RowClear ? &s.clear : i == RowNight ? &s.night : i == RowColour ? &s.colour : nullptr;
}

void ConnectHub()
{
    bum::Mod m{sizeof m, 1};
    wcscpy_s(m.id, L"CleanView");
    wcscpy_s(m.title, L"Đồ họa trong");
    m.rows = [](void*) { return static_cast<int>(std::size(kHub)); };
    m.row = [](void*, int i, bum::Row* r) {
        const HubRow& h = kHub[i];
        wcscpy_s(r->section, h.section);
        wcscpy_s(r->label, h.label);
        wcscpy_s(r->hint, h.hint);
        r->kind = h.kind;
        std::lock_guard l(g.lock);
        if (const int* v = Slider(i)) {
            r->fill = *v / 100.0f;
            swprintf_s(r->value, L"%d%%", *v);
        } else if (i == RowOn) {
            r->on = g.runner && g.settings.on;
            if (!g.runner)
                wcscpy_s(r->value, L"Không hỗ trợ");
        } else {
            const int e = i - RowEffect;
            r->on = g.effect[e] == Removed;
            if (g.effect[e] == Unknown)
                wcscpy_s(r->value, L"Không đọc được");
            else if (g.effect[e] != g.at_start[e])
                wcscpy_s(r->value, L"Mở lại game");
        }
    };
    m.slide = [](void*, int i, float f) {
        {
            std::lock_guard l(g.lock);
            int* v = Slider(i);
            if (!v)
                return;
            *v = static_cast<int>(std::lround(f * 20)) * 5;
            g.dirty = true;
        }
        SetEvent(g.wake);
    };
    m.change = [](void*, int i, int d) {
        {
            std::lock_guard l(g.lock);
            Change(i, d, true);
        }
        SetEvent(g.wake);
    };
    m.info = [](void*, wchar_t* out, int cap) {
        std::lock_guard l(g.lock);
        wcsncpy_s(out, static_cast<size_t>(cap), MakePanel().info.c_str(), _TRUNCATE);
    };
    g.link.Poll(m);
    if (g.link.connected()) {
        Log(vise::LogInfo, "settings are in the common F3 panel");
        std::lock_guard l(g.lock);
        if (g.panel_open)
            input::Hold(g.panel_open = false);
    }
}

// ---------------------------------------------------------------- worker

void Worker()
{
    Renderer draw;
    const std::wstring ini = g.dir + L"CleanView.ini";
    const std::wstring trainer_file = [] {
        std::wstring p(1024, L'\0');
        p.resize(GetModuleFileNameW(nullptr, p.data(), static_cast<DWORD>(p.size())));
        return p.substr(0, p.find_last_of(L"\\/") + 1) + L"..\\logs\\ng_g6tr_gfx.txt";
    }();
    FILETIME ini_time = FileTime(ini), trainer_time{};
    Grade trainer;
    uint64_t next_slow = 0, ini_write = 0;
    PanelState shown;
    float shown_scale = 0;
    Picture pic;
    float day = -1;               // daylight in use, follows the clock without a jump
    uint64_t day_at = 0;

    const HANDLE both[2] = {g.stop, g.wake};
    DWORD wait = 0;
    while (WaitForMultipleObjects(2, both, FALSE, wait) != WAIT_OBJECT_0) {
        const uint64_t now = GetTickCount64();
        const bool slow = now >= next_slow;
        if (slow) {
            next_slow = now + 500;
            if (!g.link.connected())
                ConnectHub();
            const FILETIME ft = FileTime(ini);
            if (!ini_write && CompareFileTime(&ft, &ini_time) != 0 && ft.dwHighDateTime) {
                ini_time = ft;
                if (std::ifstream in(ini); in) {
                    const Settings s = FromIni(in);
                    std::lock_guard l(g.lock);
                    g.settings = s;
                }
            }
            const FILETIME tt = FileTime(trainer_file);
            if (CompareFileTime(&tt, &trainer_time) != 0) {
                trainer_time = tt;
                trainer = TrainerGrade(trainer_file);
            }
        }

        Settings s;
        int ask[3];
        bool dirty, panel;
        {
            std::lock_guard l(g.lock);
            s = g.settings;
            panel = g.panel_open;
            dirty = g.dirty;
            g.dirty = false;
            std::copy_n(g.ask, 3, ask);
            std::fill_n(g.ask, 3, 0);
        }
        const int minute = g.minute;
        bool moving = false;
        if (minute >= 0) {
            const float want = Daylight(minute);
            if (day < 0) {
                day = want;
                moving = true;
                char b[64];
                snprintf(b, sizeof b, "game time %02d:%02d, daylight %.0f %%", minute / 60, minute % 60, want * 100);
                Log(vise::LogInfo, b);
            } else if (day != want) {       // after sleeping or a mission the clock jumps
                const float step = std::min<uint64_t>(now - day_at, 100) / 1500.0f;
                day += std::clamp(want - day, -step, step);
                moving = true;
            }
            day_at = now;
        }
        if (g.runner) {
            if (slow || dirty || moving) {   // repeated: the trainer sets its own when the player opens F4
                // Time not known yet (menus, loading): only the trainer's.
                const Grade m = day < 0 ? trainer : Mix(s, trainer, day);
                g.runner->grade_set(m.v, 9);
            }
            if (slow || dirty) {
                State now_is[3];
                for (int i = 0; i < 3; ++i)
                    now_is[i] = ReadEffect(kEffects[i].key);
                const bool loaded = now_is[0] != Unknown;
                {
                    std::lock_guard l(g.lock);
                    for (int i = 0; i < 3; ++i)
                        if (g.at_start[i] == Unknown)
                            g.at_start[i] = now_is[i];
                }
                const bool first_time = loaded && !s.effects_done;
                for (int i = 0; i < 3; ++i) {
                    if (first_time && now_is[i] == Kept)
                        ask[i] = 1;
                    if (!ask[i] || now_is[i] == Unknown)
                        continue;
                    const int r = g.runner->setting_set(kEffects[i].key, ask[i] > 0 ? "off" : "on");
                    Log(r == 1 ? vise::LogInfo : vise::LogWarn,
                        std::string(kEffects[i].key) + (ask[i] > 0 ? " off" : " on") +
                            (r == 1 ? ", from the next start" : ": refused, code " + std::to_string(r)));
                    now_is[i] = ReadEffect(kEffects[i].key);
                }
                std::lock_guard l(g.lock);
                std::copy_n(now_is, 3, g.effect);
                if (first_time) {
                    g.settings.effects_done = true;
                    s.effects_done = true;
                    dirty = true;
                }
            }
        }
        if (dirty)
            ini_write = now + 500;   // once, after the last key press
        if (ini_write && now >= ini_write) {
            ini_write = 0;
            std::ofstream(ini, std::ios::binary | std::ios::trunc) << ToIni(s);
            ini_time = FileTime(ini);
        }

        const float view_h = g.view_h;
        if (panel && view_h > 0) {
            std::unique_lock l(g.lock);
            PanelState p = MakePanel();
            l.unlock();
            const float scale = view_h / 1080.0f;
            if (!(p == shown) || scale != shown_scale) {
                draw.Panel(p, scale, pic);
                shown = std::move(p);
                shown_scale = scale;
                l.lock();
                std::swap(g.pic, pic);
                ++g.pic_gen;
            }
        }
        wait = panel || moving ? 30 : 250;
    }
    if (g.runner)
        g.runner->grade_set(trainer.v, 9);   // leave the picture as the trainer wants it
    if (ini_write) {
        std::lock_guard l(g.lock);
        std::ofstream(ini, std::ios::binary | std::ios::trunc) << ToIni(g.settings);
    }
}

// ---------------------------------------------------------------- game tick

// Natives may be called only here. Reads the clock, about once a second.
void __cdecl OnTick(void*, double)
{
    static uint64_t next = 0;
    const uint64_t now = GetTickCount64();
    if (now < next)
        return;
    next = now + 1000;
    int32_t have = 0;
    g.host->query_capability(g.host->ctx, {"natives", 7}, &have);
    if (!have)
        return;
    auto read = [](uint64_t hash) {
        vise::NativeCtx c{};
        c.size = sizeof c;
        return g.host->invoke_native(g.host->ctx, hash, &c) == 0 ? static_cast<int32_t>(c.returns[0]) : -1;
    };
    const int h = read(0x3D4E6E6637D30DF7), m = read(0x47DC2440B1E9DDCE);   // GET_CLOCK_HOURS, GET_CLOCK_MINUTES
    if (h >= 0 && h < 24 && m >= 0 && m < 60)
        g.minute = h * 60 + m;
}

// ---------------------------------------------------------------- overlay

void __cdecl OnHud(void*, const vise::DrawApi* d)
{
    if (!d || d->viewport_w < 100 || d->viewport_h < 100)
        return;
    g.view_h = d->viewport_h;
    static vise::UiBridge ui{};
    static const bool ok = [] {
        const HMODULE core = GetModuleHandleW(L"vise_core.dll");
        const auto get = core ? reinterpret_cast<vise::GetUiBridge>(
                                    reinterpret_cast<void*>(GetProcAddress(core, "vise_core_get_ui_bridge")))
                              : nullptr;
        const bool good = get && get(&ui, sizeof ui) && ui.size >= sizeof ui && ui.create_canvas && ui.update_canvas &&
                          ui.draw_canvas && ui.destroy_canvas;
        if (!good)
            Log(vise::LogError, "this VISE cannot draw pictures: no panel, use CleanView.ini instead");
        return good;
    }();
    static float alpha = 0;
    static uint32_t id = 0, gen = 0;
    static int w = 0, h = 0;
    static uint64_t last = GetTickCount64(), retry = 0;
    const uint64_t now = GetTickCount64();
    const float step = std::min<uint64_t>(now - last, 100) / 180.0f;
    last = now;
    std::lock_guard l(g.lock);
    alpha = std::clamp(alpha + (g.panel_open ? step : -step), 0.0f, 1.0f);
    if (!ok || alpha <= 0 || g.pic.w <= 0 || now < retry)
        return;
    if (id && (w != g.pic.w || h != g.pic.h)) {
        ui.destroy_canvas(ui.ctx, id);
        id = 0;
    }
    if (!id) {
        id = ui.create_canvas(ui.ctx, g.pic.w, g.pic.h);
        w = g.pic.w;
        h = g.pic.h;
        gen = g.pic_gen - 1;
        if (!id) {
            retry = now + 1000;
            return;
        }
    }
    if (gen != g.pic_gen && ui.update_canvas(ui.ctx, id, g.pic.rgba.data(), g.pic.rgba.size(), static_cast<uint32_t>(w) * 4))
        gen = g.pic_gen;
    ui.draw_canvas(ui.ctx, id, std::round(d->viewport_w * 0.03f), std::round(d->viewport_h * 0.2f),
                   static_cast<float>(w), static_cast<float>(h), 1, 1, 1, alpha);
}

std::wstring OwnFolder()
{
    HMODULE me = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&OwnFolder), &me);
    std::wstring p(1024, L'\0');
    p.resize(GetModuleFileNameW(me, p.data(), static_cast<DWORD>(p.size())));
    return p.substr(0, p.find_last_of(L"\\/") + 1);
}

} // namespace

extern "C" __declspec(dllexport) vise::Status __cdecl vise_plugin_init(const vise::Host* host, vise::PluginInfo* info)
{
    constexpr vise::Str kName{"CleanView", 9}, kVersion{"1.2.0", 5}, kAuthor{"Bum", 3};
    if (!host || !info)
        return 1;
    if (host->abi_major != 1 || host->size < sizeof(vise::Host))
        return 2;
    *info = {sizeof *info, 1, 4, kName, kVersion, kAuthor};
    g.host = host;
    try {
        g.dir = OwnFolder();
        const std::wstring ini = g.dir + L"CleanView.ini";
        if (std::ifstream in(ini); in)
            g.settings = FromIni(in);
        else
            std::ofstream(ini, std::ios::binary) << ToIni(g.settings);

        const RunnerTable* t = nullptr;
        const int n = FindRunnerTable(GetModuleHandleW(nullptr), &t);
        if (n == 1)
            g.runner = t;
        else
            Log(vise::LogWarn, "this runner has no colour grade for mods (" + std::to_string(n) + " tables): nothing is changed");

        if (host->register_tick(host->ctx, &OnTick, nullptr, &g.tick) != 0) {
            Log(vise::LogWarn, "no game tick: colours as at noon");
            g.minute = 12 * 60;
        }
        if (host->register_hud(host->ctx, &OnHud, nullptr, &g.hud) != 0 ||
            host->register_key(host->ctx, &OnKey, nullptr, &g.key) != 0)
            Log(vise::LogWarn, "no panel: change the settings in CleanView.ini instead");
        g.stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        g.wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        g.worker = new std::thread(Worker);
        Log(vise::LogInfo, "ready, settings panel: F" + std::to_string(g.settings.menu_key - VK_F1 + 1));
    } catch (...) {
        return 8;
    }
    return 0;
}

extern "C" __declspec(dllexport) void __cdecl vise_plugin_shutdown(const vise::Host* host)
{
    g.link.Close();
    if (g.tick.id)
        host->unregister_tick(host->ctx, g.tick);
    if (g.hud.id)
        host->unregister_hud(host->ctx, g.hud);
    if (g.key.id)
        host->unregister_key(host->ctx, g.key);
    input::Remove();
    if (g.stop)
        SetEvent(g.stop);
    if (g.worker && g.worker->joinable())
        g.worker->join();
}
