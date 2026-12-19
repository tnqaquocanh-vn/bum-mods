// BumHub: one F3 panel for all of Bum's mods. VISE plugin (.asi).
// Plugins add their page through bum_menu.h, scripts through plugins\BumMenu\*.menu.
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "../VehicleHud-src/input.h"
#include "../VehicleHud-src/render.h"
#include "../VehicleHud-src/vise_abi.h"
#include "bum_menu.h"
#include "hub_view.h"
#include "script_menu.h"

namespace {

struct Shared {
    const vise::Host* host = nullptr;
    vise::Handle hud{}, key{};
    std::wstring dir;                       // plugins\ folder
    std::mutex lock;
    std::vector<bum::Mod> mods;             // sorted by title
    std::vector<std::unique_ptr<ScriptMenu>> scripts;
    bool open = false;
    int page = 0;                           // the mod whose settings are shown
    int row = 0;
    bool side = true;                       // the keys are in the list of mods
    Picture side_pic, main_pic, card_pic, pointer_pic;
    uint32_t side_gen = 0, main_gen = 0, card_gen = 0, pointer_gen = 0;
    HubView view;                           // what the pictures show, for the mouse
    float scale = 1;
    bool card = false;                      // the colour row is chosen: wheel beside the panel
    std::atomic<float> view_h{0};
    HANDLE stop = nullptr, wake = nullptr;
    std::thread* worker = nullptr;
} g;

void Log(int level, const std::string& s)
{
    const std::string t = "[BumHub] " + s;
    g.host->log(g.host->ctx, level, {t.data(), t.size()});
}

// ---------------------------------------------------------------- pages (all under the lock)

bum::Mod* Page() { return g.page >= 0 && g.page < static_cast<int>(g.mods.size()) ? &g.mods[static_cast<size_t>(g.page)] : nullptr; }

void Tell(int on)
{
    if (const bum::Mod* m = Page(); m && m->opened)
        m->opened(m->ctx, on);
}

void Go(int page)
{
    if (page == g.page)
        return;
    Tell(0);
    g.page = page;
    g.row = 0;
    Tell(1);
}

void Open(bool on)
{
    if (on == g.open)
        return;
    g.open = on;
    g.side = true;                          // the last mod stays chosen
    input::Hold(on);
    Tell(on);
}

void Change(int row, int dir)               // dir 0 = Enter or a click
{
    const bum::Mod* m = Page();
    if (!m || row < 0 || row >= m->rows(m->ctx))
        return;
    if (!dir) {
        bum::Row r{sizeof r};
        m->row(m->ctx, row, &r);
        if (r.kind == bum::Number)
            return;
    }
    m->change(m->ctx, row, dir);
}

bool Add(const bum::Mod& m)
{
    if (m.size < sizeof m || m.abi != 1 || !m.rows || !m.row || !m.change || !m.id[0])
        return false;
    std::lock_guard l(g.lock);
    for (const auto& x : g.mods)
        if (_wcsicmp(x.id, m.id) == 0)
            return false;
    const std::wstring at = g.open && Page() ? Page()->id : L"";
    if (!g.open)
        g.page = 0;
    g.mods.push_back(m);
    std::sort(g.mods.begin(), g.mods.end(), [](const bum::Mod& a, const bum::Mod& b) {
        return CompareStringEx(L"vi-VN", 0, a.title, -1, b.title, -1, nullptr, nullptr, 0) == CSTR_LESS_THAN;
    });
    for (size_t i = 0; i < g.mods.size(); ++i)
        if (at == g.mods[i].id)
            g.page = static_cast<int>(i);
    return true;
}

void Delete(const wchar_t* id)
{
    std::lock_guard l(g.lock);
    for (size_t i = 0; i < g.mods.size(); ++i)
        if (_wcsicmp(g.mods[i].id, id) == 0) {
            g.mods.erase(g.mods.begin() + static_cast<ptrdiff_t>(i));
            g.page = g.row = 0;
            g.side = true;
            return;
        }
}

void __cdecl OnKey(void*, uint32_t vk, int32_t down, uint32_t mods)
{
    if (!down)
        return;
    const bool first = !(mods & 8);         // 8 = key held down
    {
        std::lock_guard l(g.lock);
        if (vk == VK_F3) {
            if (first)
                Open(!g.open);
        } else if (!g.open) {
            return;
        } else if (vk >= VK_F1 && vk <= VK_F12) {
            Open(false);                    // another menu's key: make room, or the arrows move both
        } else if (g.mods.empty()) {
            return;
        } else if (g.side) {
            const int n = static_cast<int>(g.mods.size());
            if (vk == VK_UP)
                Go((g.page + n - 1) % n);
            else if (vk == VK_DOWN)
                Go((g.page + 1) % n);
            else if (vk == VK_BACK && first)
                Open(false);
            else if ((vk == VK_RETURN || vk == VK_RIGHT) && first)
                g.side = false;
        } else {
            const bum::Mod& m = *Page();
            const int n = std::max(1, m.rows(m.ctx));
            if (vk == VK_UP)
                g.row = (g.row + n - 1) % n;
            else if (vk == VK_DOWN)
                g.row = (g.row + 1) % n;
            else if (vk == VK_BACK && first)
                g.side = true;
            else if (vk == VK_LEFT || vk == VK_RIGHT)
                Change(g.row, vk == VK_LEFT ? -1 : 1);
            else if (vk == VK_RETURN && first)
                Change(g.row, 0);
        }
    }
    SetEvent(g.wake);
}

HubView MakeView(uint32_t& colour)          // under the lock
{
    HubView v;
    for (const auto& m : g.mods)
        v.mods.push_back(m.title);
    v.mod = g.page;
    v.side = g.side;
    g.card = false;
    const bum::Mod* m = Page();
    if (!m) {
        v.title = L"Chưa có mod nào";
        v.info = L"Mở app Bum Mods để cài mod";
        return v;
    }
    v.title = m->title;
    const int n = std::min(m->rows(m->ctx), 40);
    g.row = v.row = std::clamp(g.row, 0, std::max(0, n - 1));
    for (int i = 0; i < n; ++i) {
        bum::Row r{sizeof r};
        m->row(m->ctx, i, &r);
        r.section[47] = r.label[63] = r.value[63] = r.hint[127] = 0;
        HubItem it{r.section, r.label, r.value, r.hint};
        if (r.kind == bum::Number)
            it.fill = std::isfinite(r.fill) ? std::clamp(r.fill, 0.0f, 1.0f) : 0.0f;
        else if (r.kind == bum::Switch)
            it.on = r.on != 0;
        else if (r.kind == bum::Colour) {
            it.swatch = r.colour & 0xFFFFFF;
            if (i == g.row && !g.side && m->set_colour) {
                g.card = true;
                colour = r.colour;
            }
        }
        v.items.push_back(std::move(it));
    }
    if (m->info) {
        wchar_t b[160] = L"";
        m->info(m->ctx, b, 160);
        b[159] = 0;
        v.info = b;
    }
    return v;
}

// ---------------------------------------------------------------- worker

void LoadScripts()
{
    const std::wstring folder = g.dir + L"BumMenu\\";
    const size_t up = g.dir.find_last_of(L"\\/", g.dir.size() - 2);
    const std::wstring root = g.dir.substr(0, up + 1);
    WIN32_FIND_DATAW d;
    const HANDLE h = FindFirstFileW((folder + L"*.menu").c_str(), &d);
    if (h == INVALID_HANDLE_VALUE)
        return;
    do {
        auto m = ScriptMenu::Load(folder + d.cFileName, root);
        if (m && Add(m->Describe()))
            g.scripts.push_back(std::move(m));
        else
            Log(vise::LogWarn, "a .menu file could not be used");
    } while (FindNextFileW(h, &d));
    FindClose(h);
}

void Worker()
{
    Renderer draw;
    HubView shown;
    float shown_scale = 0;
    uint32_t card_colour = ~0u;
    Picture side, main, card, pointer;
    const HANDLE both[2] = {g.stop, g.wake};
    while (WaitForMultipleObjects(2, both, FALSE, g.open ? 15 : 250) != WAIT_OBJECT_0) {
        std::unique_lock l(g.lock);
        for (auto& s : g.scripts)
            if (s->dirty && GetTickCount64() - s->dirty_at > 500 && !s->WriteValues())
                Log(vise::LogWarn, "cannot write a script's ini file");
        const float view_h = g.view_h;
        if (!g.open || view_h <= 0)
            continue;
        uint32_t colour = 0;
        HubView v = MakeView(colour);
        const bool has_card = g.card;
        l.unlock();
        const float real = hub_view::Scale(view_h);
        const bool resized = real != shown_scale, panel = resized || !(v == shown);
        const bool resided = resized || v.mods != shown.mods || v.mod != shown.mod || v.side != shown.side;
        if (resided)
            hub_view::DrawSide(v, real, side);
        if (panel)
            hub_view::DrawMain(v, real, main);
        if (resized)
            draw.Pointer(real, pointer);
        const bool recard = has_card && (resized || colour != card_colour);
        if (recard)
            draw.ColorCard(colour, real, card);
        card_colour = has_card ? colour : ~0u;
        shown = v;
        shown_scale = real;
        l.lock();
        g.view = std::move(v);
        if (resided) {
            std::swap(g.side_pic, side);
            ++g.side_gen;
        }
        if (panel) {
            std::swap(g.main_pic, main);
            ++g.main_gen;
        }
        if (resized) {
            std::swap(g.pointer_pic, pointer);
            ++g.pointer_gen;
        }
        if (recard) {
            std::swap(g.card_pic, card);
            ++g.card_gen;
        }
        g.scale = real;
    }
    std::lock_guard l(g.lock);
    for (auto& s : g.scripts)
        if (s->dirty)
            s->WriteValues();
}

// ---------------------------------------------------------------- overlay

struct Screen {
    uint32_t id = 0, gen = 0;
    int w = 0, h = 0;
    uint64_t retry = 0;

    void Draw(const vise::UiBridge& ui, const Picture& pic, uint32_t pic_gen, float x, float y, float a)
    {
        if (pic.w <= 0 || GetTickCount64() < retry)
            return;
        if (id && (w != pic.w || h != pic.h)) {
            ui.destroy_canvas(ui.ctx, id);
            id = 0;
        }
        if (!id) {
            id = ui.create_canvas(ui.ctx, static_cast<uint32_t>(pic.w), static_cast<uint32_t>(pic.h));
            w = pic.w;
            h = pic.h;
            gen = pic_gen - 1;
            if (!id) {
                retry = GetTickCount64() + 1000;
                return;
            }
        }
        if (gen != pic_gen && ui.update_canvas(ui.ctx, id, pic.rgba.data(), pic.rgba.size(), static_cast<uint32_t>(w) * 4))
            gen = pic_gen;
        ui.draw_canvas(ui.ctx, id, x, y, static_cast<float>(w), static_cast<float>(h), 1, 1, 1, a);
    }
};

Screen side_screen, main_screen, card_screen, pointer_screen;

const vise::UiBridge* Bridge()
{
    static vise::UiBridge ui{};
    static const bool ok = [] {
        const HMODULE core = GetModuleHandleW(L"vise_core.dll");
        const auto get = core ? reinterpret_cast<vise::GetUiBridge>(
                                    reinterpret_cast<void*>(GetProcAddress(core, "vise_core_get_ui_bridge"))) : nullptr;
        const bool good = get && get(&ui, sizeof ui) && ui.size >= sizeof ui && ui.create_canvas && ui.update_canvas &&
                          ui.draw_canvas && ui.destroy_canvas;
        if (!good)
            Log(vise::LogError, "this VISE cannot draw pictures (needs 0.7.1 or newer): no panel");
        return good;
    }();
    return ok ? &ui : nullptr;
}

void __cdecl OnHud(void*, const vise::DrawApi* d)
{
    if (!d || d->viewport_w < 100 || d->viewport_h < 100)
        return;
    g.view_h = d->viewport_h;
    const vise::UiBridge* ui = Bridge();
    if (!ui)
        return;
    static float alpha = 0, card_alpha = 0;
    static bool was_down = true;
    static enum { Nothing, OnWheel, OnSlider } drag = Nothing;
    static int drag_row = 0;
    static uint64_t last = GetTickCount64();
    const uint64_t now = GetTickCount64();
    const float step = std::min<uint64_t>(now - last, 100) / 180.0f;
    last = now;
    std::lock_guard l(g.lock);
    auto fade = [step](float& a, bool on) { a = std::clamp(a + (on ? step : -step), 0.0f, 1.0f); };
    fade(alpha, g.open && g.main_gen);
    fade(card_alpha, g.open && g.card && g.card_gen);
    if (alpha <= 0) {
        drag = Nothing;
        was_down = true;                    // a button already down when the panel opens is not a click
        return;
    }
    const float k = g.scale, w = (hub_view::kSideW + hub_view::kMainW) * k;
    const float px = std::round(d->viewport_w * 0.03f), py = std::round((d->viewport_h - hub_view::kH * k) * 0.42f);
    const float cx = px + std::round(w + 12 * k);
    const input::Mouse m = g.open ? input::Read() : input::Mouse{};
    const float mx = m.x * d->viewport_w, my = m.y * d->viewport_h;
    if (m.ok) {
        const float ux = (mx - px) / k, uy = (my - py) / k, wx = (mx - cx) / k;
        if (!m.down)
            drag = Nothing;
        if (m.down && !was_down) {
            if (g.card && Wheel::Inside(wx, uy)) {
                drag = OnWheel;
                drag_row = g.row;
            } else if (const HubHit h = hub_view::Hit(g.view, ux, uy); h.what == HubHit::Mod && h.index < static_cast<int>(g.mods.size())) {
                Go(h.index);
                g.side = false;
            } else if (h.what != HubHit::None && g.view.mod == g.page && h.index < static_cast<int>(g.view.items.size())) {
                g.side = false;
                g.row = h.index;
                if (h.what == HubHit::Slider) {
                    drag = OnSlider;
                    drag_row = h.index;
                } else if (h.what == HubHit::Less || h.what == HubHit::More) {
                    Change(h.index, h.what == HubHit::Less ? -1 : 1);
                } else if (g.view.items[static_cast<size_t>(h.index)].on >= 0) {
                    Change(h.index, 0);
                }
            }
            SetEvent(g.wake);
        }
        was_down = m.down;
        if (const bum::Mod* mod = Page(); mod && drag != Nothing && drag_row < mod->rows(mod->ctx)) {
            if (drag == OnWheel && mod->set_colour)
                mod->set_colour(mod->ctx, drag_row, Wheel::At(wx, uy));
            else if (drag == OnSlider && mod->slide)
                mod->slide(mod->ctx, drag_row, hub_view::SliderAt(ux));
        }
    } else {
        drag = Nothing;
        was_down = true;
    }
    side_screen.Draw(*ui, g.side_pic, g.side_gen, px, py, alpha);
    main_screen.Draw(*ui, g.main_pic, g.main_gen, px + static_cast<float>(g.side_pic.w), py, alpha);
    if (card_alpha > 0)
        card_screen.Draw(*ui, g.card_pic, g.card_gen, cx, py, std::min(card_alpha, alpha));
    if (m.ok && !m.shown)
        pointer_screen.Draw(*ui, g.pointer_pic, g.pointer_gen, std::round(mx), std::round(my), alpha);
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

extern "C" __declspec(dllexport) int __cdecl bum_add(const bum::Mod* m) { return g.worker && m && Add(*m); }
extern "C" __declspec(dllexport) void __cdecl bum_remove(const wchar_t* id) { if (id) Delete(id); }

extern "C" __declspec(dllexport) vise::Status __cdecl vise_plugin_init(const vise::Host* host, vise::PluginInfo* info)
{
    constexpr vise::Str kName{"BumHub", 6}, kVersion{"1.0.0", 5}, kAuthor{"Bum", 3};
    if (!host || !info)
        return 1;
    if (host->abi_major != 1 || host->size < sizeof(vise::Host))
        return 2;
    *info = {sizeof *info, 1, 4, kName, kVersion, kAuthor};
    g.host = host;
    try {
        g.dir = OwnFolder();
        if (host->register_hud(host->ctx, &OnHud, nullptr, &g.hud) != 0 ||
            host->register_key(host->ctx, &OnKey, nullptr, &g.key) != 0) {
            Log(vise::LogError, "cannot register (is enable_overlay = true in vise.ini?)");   // the mods keep their own panels
            return 7;
        }
        LoadScripts();
        g.stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        g.wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        g.worker = new std::thread(Worker);
        Log(vise::LogInfo, "ready, F3 opens the panel of all mods, " + std::to_string(g.scripts.size()) + " script pages");
    } catch (...) {
        return 8;
    }
    return 0;
}

extern "C" __declspec(dllexport) void __cdecl vise_plugin_shutdown(const vise::Host* host)
{
    if (g.hud.id)
        host->unregister_hud(host->ctx, g.hud);
    if (g.key.id)
        host->unregister_key(host->ctx, g.key);
    input::Remove();
    if (g.stop)
        SetEvent(g.stop);
    if (g.worker && g.worker->joinable())
        g.worker->join();
    std::lock_guard l(g.lock);
    g.mods.clear();
}
