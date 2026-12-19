#include "input.h"

#include <windows.h>

#include <atomic>
#include <cstring>

namespace input {
namespace {

std::atomic<bool> held{false};
std::atomic<bool> held_back[256];       // key was down while the panel had it: hidden until let go
std::atomic<uint64_t> centred_at{0};    // last time the runner put the pointer to its centre
std::atomic<long> centre_x{0}, centre_y{0};

int LeftButton() { return GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON; }

bool PanelKey(int vk)
{
    return vk == VK_UP || vk == VK_DOWN || vk == VK_LEFT || vk == VK_RIGHT || vk == VK_RETURN || vk == VK_BACK || vk == LeftButton();
}

decltype(&GetAsyncKeyState) real_key = nullptr;
decltype(&GetRawInputData) real_raw = nullptr;
decltype(&GetCursorPos) real_get = nullptr;
decltype(&SetCursorPos) real_set = nullptr;

SHORT WINAPI KeyState(int vk)
{
    const SHORT s = real_key(vk);
    if (vk <= 0 || vk > 255)
        return s;
    if (held && PanelKey(vk)) {
        held_back[vk] = s < 0;
        return 0;
    }
    if (held_back[vk]) {
        if (s < 0)
            return 0;
        held_back[vk] = false;
    }
    return s;
}

UINT WINAPI RawData(HRAWINPUT h, UINT what, LPVOID data, PUINT size, UINT header)
{
    const UINT n = real_raw(h, what, data, size, header);
    if (held && data && what == RID_INPUT && n != static_cast<UINT>(-1) && n >= sizeof(RAWINPUTHEADER) + sizeof(RAWMOUSE)) {
        auto* r = static_cast<RAWINPUT*>(data);
        if (r->header.dwType == RIM_TYPEMOUSE)
            r->data.mouse.lLastX = r->data.mouse.lLastY = 0;
    }
    return n;
}

// Without its 1:1 look the runner steers by pulling the pointer back to the centre.
BOOL WINAPI SetPos(int x, int y)
{
    centre_x = x;
    centre_y = y;
    centred_at = GetTickCount64();
    return held ? TRUE : real_set(x, y);
}

BOOL WINAPI GetPos(LPPOINT p)
{
    if (held && p && centred_at) {
        *p = {centre_x, centre_y};
        return TRUE;
    }
    return real_get(p);
}

struct Patch { const char* name; void* to; void** real; void** slot; };
Patch patches[] = {
    {"GetAsyncKeyState", reinterpret_cast<void*>(&KeyState), reinterpret_cast<void**>(&real_key), nullptr},
    {"GetRawInputData", reinterpret_cast<void*>(&RawData), reinterpret_cast<void**>(&real_raw), nullptr},
    {"SetCursorPos", reinterpret_cast<void*>(&SetPos), reinterpret_cast<void**>(&real_set), nullptr},
    {"GetCursorPos", reinterpret_cast<void*>(&GetPos), reinterpret_cast<void**>(&real_get), nullptr},
};

void Put(void** slot, void* value)
{
    DWORD old = 0;
    if (!VirtualProtect(slot, sizeof *slot, PAGE_READWRITE, &old))
        return;
    InterlockedExchangePointer(slot, value);
    VirtualProtect(slot, sizeof *slot, old, &old);
}

void PatchRunner()
{
    auto* base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
    const auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress)
        return;
    for (auto* d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); d->Name; ++d) {
        if (_stricmp(reinterpret_cast<const char*>(base + d->Name), "user32.dll") != 0 || !d->OriginalFirstThunk)
            continue;
        auto* name = reinterpret_cast<IMAGE_THUNK_DATA*>(base + d->OriginalFirstThunk);
        auto* slot = reinterpret_cast<IMAGE_THUNK_DATA*>(base + d->FirstThunk);
        for (; name->u1.AddressOfData; ++name, ++slot) {
            if (IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal))
                continue;
            const char* n = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + name->u1.AddressOfData)->Name;
            for (Patch& p : patches)
                if (!p.slot && strcmp(n, p.name) == 0) {
                    p.slot = reinterpret_cast<void**>(&slot->u1.Function);
                    *p.real = *p.slot;         // before the switch: a call may come at once
                    Put(p.slot, p.to);
                }
        }
    }
}

// ---------------- the window: a click on the panel is not a click in the game

HWND window = nullptr;
WNDPROC before = nullptr;

LRESULT CALLBACK WindowProc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    if (held && (m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK))
        return 0;
    return CallWindowProcW(before, w, m, wp, lp);
}

HWND GameWindow()
{
    const HWND w = GetForegroundWindow();
    DWORD pid = 0;
    if (w)
        GetWindowThreadProcessId(w, &pid);
    return pid == GetCurrentProcessId() ? w : nullptr;
}

} // namespace

void Hold(bool on)
{
    if (on) {
        static bool patched = false;
        if (!patched) {
            patched = true;
            PatchRunner();
        }
        const HWND w = GameWindow();
        if (w && !window) {
            window = w;
            before = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(w, GWLP_WNDPROC));
            SetWindowLongPtrW(w, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&WindowProc));
        }
        if (GetTickCount64() - centred_at > 1000)
            centred_at = 0;
    }
    held = on;
}

Mouse Read()
{
    Mouse m;
    const HWND w = GameWindow();
    POINT p;
    RECT r;
    if (!w || !GetCursorPos(&p) || !ScreenToClient(w, &p) || !GetClientRect(w, &r) || r.right <= 0 || r.bottom <= 0)
        return m;
    m.ok = true;
    m.x = static_cast<float>(p.x) / r.right;
    m.y = static_cast<float>(p.y) / r.bottom;
    m.down = GetAsyncKeyState(LeftButton()) < 0;
    CURSORINFO c{sizeof c, 0, nullptr, {}};
    m.shown = GetCursorInfo(&c) && (c.flags & CURSOR_SHOWING) && c.hCursor;
    return m;
}

void Remove()
{
    held = false;
    for (Patch& p : patches)
        if (p.slot && *p.slot == p.to)
            Put(p.slot, *p.real);
    bool ours = true;
    if (window && IsWindow(window)) {
        if (GetWindowLongPtrW(window, GWLP_WNDPROC) == reinterpret_cast<LONG_PTR>(&WindowProc))
            SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(before));
        else
            ours = false;
    }
    for (const Patch& p : patches)
        ours &= !p.slot || *p.slot != p.to;
    HMODULE me = nullptr;
    if (!ours)   // somebody else hooked on top of us and still calls us: stay in memory
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           reinterpret_cast<LPCWSTR>(&WindowProc), &me);
    Sleep(30);   // let a call that is inside one of ours get out
}

} // namespace input
