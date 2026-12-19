// Stand-in for vise_core.dll in the test: hands the picture functions of test_host on.
#include <windows.h>
#include <cstdint>
extern "C" __declspec(dllexport) int __cdecl vise_core_get_ui_bridge(void* out, uint32_t size)
{
    auto f = reinterpret_cast<int(__cdecl*)(void*, uint32_t)>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(nullptr), "host_bridge")));
    return f ? f(out, size) : 0;
}
