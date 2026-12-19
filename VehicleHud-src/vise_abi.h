// The part of the VISE plugin ABI (1.8) this mod uses, written out by hand.
// Layouts follow sdk/include/vise.h of VISE 0.7.1 (MIT, letilav0/VISE).
#pragma once
#include <cstddef>
#include <cstdint>

namespace vise {

using Status = int32_t;                     // 0 = OK
struct Str { const char* data; size_t len; };
struct Handle { uint32_t id, generation; };
enum Log : int32_t { LogInfo = 2, LogWarn = 3, LogError = 4 };

struct NativeCtx {
    uint32_t size, arg_count, return_count, flags;
    uint64_t args[32];
    uint64_t returns[4];
};

struct TargetImage {
    uint32_t size, coff_timestamp;
    uint64_t base, image_size;
    Str build;
};

struct PluginInfo {
    uint32_t size;
    uint16_t abi_major, abi_minor;
    Str name, version, author;
};

// Only the leading fields; the draw functions after them are not used here.
struct DrawApi {
    uint32_t size;
    void* ctx;
    float viewport_w, viewport_h;
};

using TickFn = void(__cdecl*)(void* user, double dt);
using HudFn = void(__cdecl*)(void* user, const DrawApi* draw);
using KeyFn = void(__cdecl*)(void* user, uint32_t vk, int32_t down, uint32_t mods);
using Unused = void (*)();

struct Host {
    uint32_t size;
    uint16_t abi_major, abi_minor;
    void* ctx;
    void(__cdecl* log)(void*, int32_t level, Str);
    Status(__cdecl* register_tick)(void*, TickFn, void* user, Handle*);
    Status(__cdecl* unregister_tick)(void*, Handle);
    Status(__cdecl* query_capability)(void*, Str, int32_t*);
    Unused register_ui, unregister_ui;
    Status(__cdecl* invoke_native)(void*, uint64_t hash, NativeCtx*);
    Unused invoke_interface, resolve_native_name, is_menu_open;
    Status(__cdecl* target_image)(void*, TargetImage*);
    Unused subscribe_event, unsubscribe_event, emit_event;
    Unused register_script, unregister_script, script_wait;
    Status(__cdecl* register_hud)(void*, HudFn, void* user, Handle*);
    Status(__cdecl* unregister_hud)(void*, Handle);
    Status(__cdecl* register_key)(void*, KeyFn, void* user, Handle*);
    Status(__cdecl* unregister_key)(void*, Handle);
};

// vise_core_get_ui_bridge() of vise_core.dll: pictures drawn from memory.
struct UiBridge {
    uint32_t size;
    void* ctx;
    Unused widgets[20];   // begin_window .. draw_text_ex
    uint32_t(__cdecl* create_canvas)(void*, uint32_t w, uint32_t h);
    int(__cdecl* update_canvas)(void*, uint32_t id, const uint8_t* rgba, size_t bytes, uint32_t stride);
    int(__cdecl* draw_canvas)(void*, uint32_t id, float x, float y, float w, float h,
                              float r, float g, float b, float a);
    void(__cdecl* destroy_canvas)(void*, uint32_t id);
};
using GetUiBridge = int(__cdecl*)(void* out, uint32_t size);

} // namespace vise
