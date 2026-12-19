// dxgi.dll beside the game: loads ReShade64.dll without starving the game of low memory, by Bum.
//
// GTA VI needs one 185 MiB block below 4 GiB, and Vodka keeps 256 to 512 MiB free there for it
// (larp-hle xmem.rs). With ReShade in the process that space is in pieces by the time Vodka asks,
// and the game stops a second after its start. So this DLL, loaded before everything else, holds
// the space and lets go at the moment Vodka asks for it. Everything else goes to Windows' own dxgi.
// control.cpp connects the look to the F3 panel.
//
// A build of the game that does not ask that way is left alone: no ReShade. And when the game
// died twice in a row while starting, the look stays off until the app switches it on again.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "control.h"

#define FORWARD(name) __pragma(comment(linker, "/export:" #name "=\\\\.\\GLOBALROOT\\SystemRoot\\System32\\dxgi.dll." #name))
FORWARD(ApplyCompatResolutionQuirking)
FORWARD(CompatString)
FORWARD(CompatValue)
FORWARD(CreateDXGIFactory)
FORWARD(CreateDXGIFactory1)
FORWARD(CreateDXGIFactory2)
FORWARD(DXGID3D10CreateDevice)
FORWARD(DXGID3D10CreateLayeredDevice)
FORWARD(DXGID3D10GetLayeredDeviceSize)
FORWARD(DXGID3D10RegisterLayers)
FORWARD(DXGIDeclareAdapterRemovalSupport)
FORWARD(DXGIDisableVBlankVirtualization)
FORWARD(DXGIDumpJournal)
FORWARD(DXGIGetDebugInterface1)
FORWARD(DXGIReportAdapterConfiguration)
FORWARD(PIXBeginCapture)
FORWARD(PIXEndCapture)
FORWARD(PIXGetCaptureState)
FORWARD(SetAppCompatStringPointer)
FORWARD(UpdateHMDEmulationStatus)

namespace {

using Alloc2 = PVOID(WINAPI*)(HANDLE, PVOID, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER*, ULONG);
constexpr SIZE_T MiB = 1024 * 1024;
Alloc2 g_alloc2;
void* volatile g_held;
wchar_t g_log[MAX_PATH], g_tries[MAX_PATH];
volatile LONG g_asked;

void Log(const char* text, SIZE_T mib)
{
    char line[160];
    int n = sprintf_s(line, "%s %zu MiB\r\n", text, mib);
    HANDLE f = CreateFileW(g_log, FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD done;
    WriteFile(f, line, DWORD(n), &done, nullptr);
    CloseHandle(f);
}

SIZE_T LargestLowBlock()
{
    SIZE_T best = 0;
    MEMORY_BASIC_INFORMATION m;
    for (BYTE* p = nullptr; p < (BYTE*)0xFFFF0000ull && VirtualQuery(p, &m, sizeof m); p = (BYTE*)m.BaseAddress + m.RegionSize)
        if (m.State == MEM_FREE) {
            SIZE_T end = (std::min)((SIZE_T)m.BaseAddress + m.RegionSize, (SIZE_T)0x100000000ull);
            best = (std::max)(best, end - (SIZE_T)m.BaseAddress);
        }
    return best / MiB;
}

// How many starts in a row did not get through their first half minute.
int Tries()
{
    char b[4]{};
    DWORD got = 0;
    HANDLE f = CreateFileW(g_tries, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return 0;
    ReadFile(f, b, 1, &got, nullptr);
    CloseHandle(f);
    return got && b[0] > '0' && b[0] <= '9' ? b[0] - '0' : 0;
}

DWORD WINAPI StartedWell(void*)
{
    Sleep(30000);
    DeleteFileW(g_tries);
    return 0;
}

void CountTry()
{
    const char n = char('0' + (std::min)(Tries() + 1, 9));
    DWORD done;
    HANDLE f = CreateFileW(g_tries, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    WriteFile(f, &n, 1, &done, nullptr);
    CloseHandle(f);
    if (HANDLE t = CreateThread(nullptr, 0, StartedWell, nullptr, 0, nullptr)) CloseHandle(t);
}

bool AsksForLowBlock(SIZE_T size, const MEM_EXTENDED_PARAMETER* p, ULONG n)
{
    if (size < 128 * MiB) return false;
    for (ULONG i = 0; i < n; i++)
        if (p[i].Type == MemExtendedParameterAddressRequirements && p[i].Pointer) {
            auto high = (SIZE_T)((MEM_ADDRESS_REQUIREMENTS*)p[i].Pointer)->HighestEndingAddress;
            return high && high <= 0xFFFFFFFFull;
        }
    return false;
}

PVOID WINAPI HookedAlloc2(HANDLE process, PVOID base, SIZE_T size, ULONG kind, ULONG protect, MEM_EXTENDED_PARAMETER* p, ULONG n)
{
    if (!g_asked && !base && AsksForLowBlock(size, p, n) && !InterlockedExchange(&g_asked, 1)) {
        CountTry();
        if (void* held = InterlockedExchangePointer(&g_held, nullptr)) {
            VirtualFree(held, 0, MEM_RELEASE);
            Log("handed over, largest low block", LargestLowBlock());
        }
    }
    return g_alloc2(process, base, size, kind, protect, p, n);
}

// Points the program's own import of `name` at `to`. Returns what it pointed at.
void* PatchImport(const char* name, void* to)
{
    auto base = (BYTE*)GetModuleHandleW(nullptr);
    auto nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return nullptr;
    for (auto d = (IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress); d->Name; d++) {
        if (!d->OriginalFirstThunk) continue;
        auto names = (IMAGE_THUNK_DATA*)(base + d->OriginalFirstThunk);
        auto slots = (IMAGE_THUNK_DATA*)(base + d->FirstThunk);
        for (; names->u1.AddressOfData; names++, slots++) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            if (strcmp(((IMAGE_IMPORT_BY_NAME*)(base + names->u1.AddressOfData))->Name, name)) continue;
            DWORD old;
            if (!VirtualProtect(slots, sizeof *slots, PAGE_READWRITE, &old)) return nullptr;
            void* was = (void*)slots->u1.Function;
            slots->u1.Function = (ULONGLONG)to;
            VirtualProtect(slots, sizeof *slots, old, &old);
            return was;
        }
    }
    return nullptr;
}

// False: not a build of the game this was made for.
bool HoldLowMemory()
{
    g_alloc2 = (Alloc2)GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "VirtualAlloc2");
    // Nobody would ever take the block back without the hook, so no hook, no block.
    if (!g_alloc2 || !PatchImport("VirtualAlloc2", (void*)HookedAlloc2)) return false;
    Log("start, largest low block", LargestLowBlock());
    MEM_ADDRESS_REQUIREMENTS need{};
    need.HighestEndingAddress = (void*)0xFFFFFFFFull;
    MEM_EXTENDED_PARAMETER p{};
    p.Type = MemExtendedParameterAddressRequirements;
    p.Pointer = &need;
    for (SIZE_T mib : std::initializer_list<SIZE_T>{ 640, 512, 384, 256 })
        if ((g_held = g_alloc2(GetCurrentProcess(), nullptr, mib * MiB, MEM_RESERVE, PAGE_NOACCESS, &p, 1)) != nullptr) {
            Log("held", mib);
            return true;
        }
    Log("could not hold", 256);
    return true;
}

} // namespace

BOOL WINAPI DllMain(HINSTANCE self, DWORD why, LPVOID)
{
    if (why != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(self);
    wchar_t path[MAX_PATH];
    DWORD n = GetModuleFileNameW(self, path, MAX_PATH);
    if (!n || n >= MAX_PATH - 8) return TRUE;
    *(wcsrchr(path, L'\\') + 1) = 0;
    control::SetFolder(path);
    wcscpy_s(g_tries, path);
    wcscat_s(g_tries, L"BumShade.thu");
    wcscpy_s(g_log, path);
    wcscat_s(g_log, L"BumShade.log");
    DeleteFileW(g_log);
    if (Tries() >= 2) { Log("off: the game died while starting, times", Tries()); return TRUE; }
    if (!HoldLowMemory()) return TRUE;             // the launcher, or an unknown build
    control::PrepareConfig();
    wcscat_s(path, L"ReShade64.dll");
    HMODULE shade = LoadLibraryW(path);
    if (!shade) Log("ReShade64.dll did not load, error", GetLastError());
    else if (!control::Connect(self, shade)) Log("the F3 panel cannot reach ReShade", 0);
    return TRUE;
}
