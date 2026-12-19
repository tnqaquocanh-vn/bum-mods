// How a mod puts its settings into the common F3 panel (BumHub.asi).
//
// Keep a `bum::Link` in the mod and call Poll() from a worker thread about once a second. While
// connected() is true the hub owns the F3 key, the drawing and the mouse: show no panel of your own.
// All calls back come under the hub's lock, from the overlay, key or hub worker thread.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <cstdint>

namespace bum {

enum RowKind : uint32_t { Number, Choice, Switch, Colour };   // Number: slider. Switch: on/off. Colour: shows the wheel

struct Row {
    uint32_t size;
    uint32_t kind;
    uint32_t colour;          // 0xRRGGBB, for Colour
    int32_t on;               // 0 or 1, for Switch
    float fill;               // 0..1, for Number: where the slider stands
    wchar_t section[48];      // title of the group; rows of one group follow each other
    wchar_t label[64];
    wchar_t value[64];        // for Switch normally empty
    wchar_t hint[128];        // one line that says what it does
};

struct Mod {
    uint32_t size;
    uint32_t abi;             // 1
    void* ctx;
    wchar_t id[32];           // file name without .asi
    wchar_t title[48];
    int(__cdecl* rows)(void* ctx);
    void(__cdecl* row)(void* ctx, int i, Row* out);
    void(__cdecl* change)(void* ctx, int i, int dir);               // -1, +1, 0 = Enter
    void(__cdecl* set_colour)(void* ctx, int i, uint32_t colour);   // may be null
    void(__cdecl* slide)(void* ctx, int i, float fill);             // slider dragged there, may be null
    void(__cdecl* info)(void* ctx, wchar_t* out, int cap);          // one line under the title, may be null
    void(__cdecl* opened)(void* ctx, int on);                       // this mod's page is on screen, may be null
};

class Link {
public:
    bool connected() const { return on_; }
    void Poll(const Mod& m)
    {
        if (on_)
            return;
        const HMODULE hub = GetModuleHandleW(L"BumHub.asi");
        const auto add = hub ? reinterpret_cast<int(__cdecl*)(const Mod*)>(
                                   reinterpret_cast<void*>(GetProcAddress(hub, "bum_add"))) : nullptr;
        if (add && add(&m)) {
            id_ = m.id;
            on_ = true;
        }
    }
    void Close()              // before the mod unloads; never while holding a lock its callbacks take
    {
        const HMODULE hub = on_ ? GetModuleHandleW(L"BumHub.asi") : nullptr;
        const auto del = hub ? reinterpret_cast<void(__cdecl*)(const wchar_t*)>(
                                   reinterpret_cast<void*>(GetProcAddress(hub, "bum_remove"))) : nullptr;
        if (del)
            del(id_);
        on_ = false;
    }

private:
    std::atomic<bool> on_{false};
    const wchar_t* id_ = L"";
};

} // namespace bum
