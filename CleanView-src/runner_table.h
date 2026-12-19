// The table this Vodka build gives to its mods (apps/larp/src/mods.rs, "larp_mod_host", version 3).
// It is handed only to files in mods\, so a VISE plugin has to look it up: a constant in the
// runner's read-only data, "size, version" and then nothing but pointers into its code.
#pragma once
#include <windows.h>

#include <cstdint>

struct RunnerTable {
    uint32_t size, version;
    int(__cdecl* setting_get)(const char* key, char* out, int cap);       // JSON; -1 not loaded or no such key
    int(__cdecl* setting_set)(const char* key, const char* value);        // 1 ok, 0 bad, -1 not loaded, -2 fixed from outside
    void(__cdecl* grade_set)(const float* values, int n);
    void* nr_set;
    void* nr_status;
    void* prompts_mode;
};

// How many tables there are (only exactly one is trusted); the first goes to *out.
inline int FindRunnerTable(HMODULE exe, const RunnerTable** out)
{
    const auto* base = reinterpret_cast<const uint8_t*>(exe);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const IMAGE_SECTION_HEADER* s = IMAGE_FIRST_SECTION(nt);
    const int n = nt->FileHeader.NumberOfSections;
    auto code = [&](uint64_t p) {
        for (int i = 0; i < n; ++i)
            if (s[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) {
                const uint64_t a = reinterpret_cast<uint64_t>(base) + s[i].VirtualAddress;
                if (p >= a && p < a + s[i].Misc.VirtualSize)
                    return true;
            }
        return false;
    };
    int found = 0;
    __try {
        for (int i = 0; i < n; ++i) {
            if (memcmp(s[i].Name, ".rdata", 7) != 0 && memcmp(s[i].Name, ".data\0", 6) != 0)
                continue;
            const uint8_t* a = base + s[i].VirtualAddress;
            for (size_t at = 0; at + sizeof(RunnerTable) <= s[i].Misc.VirtualSize; at += 8) {
                const auto* t = reinterpret_cast<const RunnerTable*>(a + at);
                if (t->size < sizeof(RunnerTable) || t->size > 128 || t->size % 8 || t->version < 3 || t->version > 9 ||
                    at + t->size > s[i].Misc.VirtualSize)
                    continue;
                bool ok = true;
                for (uint32_t k = 8; ok && k < t->size; k += 8)
                    ok = code(*reinterpret_cast<const uint64_t*>(a + at + k));
                if (ok && ++found == 1)
                    *out = t;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return found;
}
