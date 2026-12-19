#include "control.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include "include/reshade.hpp"

using Runtime = reshade::api::effect_runtime;

namespace {

struct Wish {
    bool on = true;
    int look = 0;
    int plus[4]{};                            // -50 to 50
    bool operator==(const Wish&) const = default;
};
const char* const kLook[2] = {"phim", "tuoi"};
const char* const kPreset[2] = {"1 Bum Nhu phim.ini", "2 Bum Tuoi sang.ini"};
const char* const kPlus[4] = {"sang", "tuongphan", "dam", "am"};
const char* const kUniform[4] = {"PlusLight", "PlusContrast", "PlusColour", "PlusWarmth"};

// The game has more than one picture chain at times; each has its own state.
struct Seen { Runtime* rt = nullptr; bool known = false, on = true; int look = -1; };

wchar_t g_folder[MAX_PATH], g_ini[MAX_PATH];
Wish g_wish;
Seen g_seen[8];
uint64_t g_stamp, g_next[8];
SRWLOCK g_lock = SRWLOCK_INIT;

uint64_t Stamp()
{
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(g_ini, GetFileExInfoStandard, &d)) return 0;
    return uint64_t(d.ftLastWriteTime.dwHighDateTime) << 32 | d.ftLastWriteTime.dwLowDateTime;
}

std::string ReadIni()
{
    std::string s;
    HANDLE f = CreateFileW(g_ini, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return s;
    char b[4096];
    DWORD got = 0;
    if (ReadFile(f, b, sizeof b, &got, nullptr)) s.assign(b, got);
    CloseHandle(f);
    return s;
}

bool Value(const std::string& s, const char* key, std::string& out)
{
    const size_t n = strlen(key);
    for (size_t at = 0; at < s.size();) {
        const size_t end = std::min(s.find('\n', at), s.size());
        size_t a = s.find_first_not_of(" \t", at);
        if (a < end && !s.compare(a, n, key)) {
            a = s.find_first_not_of(" \t", a + n);
            if (a < end && s[a] == '=') {
                a = s.find_first_not_of(" \t", a + 1);
                size_t b = end;
                while (a < b && isspace(static_cast<unsigned char>(s[b - 1]))) --b;
                out = a < b ? s.substr(a, b - a) : std::string();
                return !out.empty();
            }
        }
        at = end + 1;
    }
    return false;
}

void WriteIni(const Wish& w)
{
    char b[512];
    const int n = sprintf_s(b, "; Bo mau cua Bum. Chinh bang F3 trong game.\r\non = %d\r\nlook = %s\r\nsang = %d\r\ntuongphan = %d\r\ndam = %d\r\nam = %d\r\n",
                            w.on, kLook[w.look], w.plus[0], w.plus[1], w.plus[2], w.plus[3]);
    HANDLE f = CreateFileW(g_ini, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD done;
    WriteFile(f, b, DWORD(n), &done, nullptr);
    CloseHandle(f);
    g_stamp = Stamp();
}

void Refresh()
{
    const uint64_t now = Stamp();
    if (!now) { WriteIni(g_wish); return; }
    if (now == g_stamp) return;
    const std::string s = ReadIni();
    std::string v;
    if (!Value(s, "on", v)) return;           // caught half written: next time
    Wish w = g_wish;
    w.on = v == "1" || v == "true" || v == "on";
    if (Value(s, "look", v)) w.look = v == kLook[1] ? 1 : 0;
    for (int i = 0; i < 4; ++i)
        if (Value(s, kPlus[i], v)) w.plus[i] = std::clamp(atoi(v.c_str()), -50, 50);
    g_stamp = now;
    g_wish = w;
}

int LookOf(Runtime* rt)
{
    char path[1024]{};
    size_t n = sizeof path;
    rt->get_current_preset_path(path, &n);
    const char* name = strrchr(path, '\\');
    name = name ? name + 1 : path;
    for (int i = 0; i < 2; ++i) if (!_stricmp(name, kPreset[i])) return i;
    return -1;                                // a preset of the player's own
}

void SetLook(Runtime* rt, int look)
{
    wchar_t w[MAX_PATH];
    char path[MAX_PATH * 3];
    swprintf_s(w, L"%sreshade-presets\\%hs", g_folder, kPreset[look]);
    if (GetFileAttributesW(w) != INVALID_FILE_ATTRIBUTES && WideCharToMultiByte(CP_UTF8, 0, w, -1, path, sizeof path, nullptr, nullptr))
        rt->set_current_preset_path(path);
}

void OnPresent(Runtime* rt)
{
    int at = -1;
    for (int i = 0; i < 8; ++i) if (g_seen[i].rt == rt) at = i;
    const uint64_t now = GetTickCount64();
    if (at < 0 || now < g_next[at]) return;
    g_next[at] = now + 200;
    AcquireSRWLockExclusive(&g_lock);
    Seen& s = g_seen[at];
    const Wish before = g_wish;
    Refresh();
    const bool on = rt->get_effects_state();
    const int look = LookOf(rt);
    if (s.known && g_wish == before) {        // a key moved something since the last look
        Wish w = g_wish;
        if (on != s.on) w.on = on;
        if (look != s.look && look >= 0) w.look = look;
        if (!(w == g_wish)) { g_wish = w; WriteIni(w); }
    }
    const bool asked = !s.known || before.look != g_wish.look || (s.look >= 0 && s.look != g_wish.look);
    if (on != g_wish.on) rt->set_effects_state(g_wish.on);
    if (asked && look != g_wish.look) SetLook(rt, g_wish.look);
    s.known = true;
    s.on = rt->get_effects_state();
    s.look = LookOf(rt);
    for (int i = 0; i < 4; ++i)               // a reload or another preset puts them back to 0
        if (const auto u = rt->find_uniform_variable("BumReal.fx", kUniform[i]); u != 0) {
            float is = 0, want = static_cast<float>(g_wish.plus[i]) / 50.0f;
            rt->get_uniform_value_float(u, &is, 1, 0);
            if (is != want) rt->set_uniform_value_float(u, &want, 1, 0);
        }
    ReleaseSRWLockExclusive(&g_lock);
}

void OnInit(Runtime* rt)
{
    AcquireSRWLockExclusive(&g_lock);
    Seen* free = nullptr;
    for (Seen& s : g_seen) { if (s.rt == rt) { s = {rt}; free = nullptr; break; } if (!s.rt && !free) free = &s; }
    if (free) *free = {rt};
    ReleaseSRWLockExclusive(&g_lock);
}

void OnDestroy(Runtime* rt)
{
    AcquireSRWLockExclusive(&g_lock);
    for (Seen& s : g_seen) if (s.rt == rt) s = {};
    ReleaseSRWLockExclusive(&g_lock);
}

} // namespace

void control::SetFolder(const wchar_t* game)
{
    wcscpy_s(g_folder, game);
    swprintf_s(g_ini, L"%splugins\\BumShade.ini", game);
}

// In performance mode ReShade bakes the values into the shader, and the panel could not move them.
void control::PrepareConfig()
{
    for (const wchar_t* name : {L"ReShade.ini", L"ReShade2.ini"}) {
        wchar_t f[MAX_PATH];
        swprintf_s(f, L"%s%s", g_folder, name);
        if (GetPrivateProfileIntW(L"GENERAL", L"PerformanceMode", 0, f))
            WritePrivateProfileStringW(L"GENERAL", L"PerformanceMode", L"0", f);
    }
}

bool control::Connect(HMODULE self, HMODULE shade)
{
    if (!reshade::register_addon(self, shade)) return false;
    reshade::register_event<reshade::addon_event::init_effect_runtime>(OnInit);
    reshade::register_event<reshade::addon_event::destroy_effect_runtime>(OnDestroy);
    reshade::register_event<reshade::addon_event::reshade_present>(OnPresent);
    return true;
}
