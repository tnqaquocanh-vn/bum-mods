#pragma once
#include <windows.h>

// The F3 panel writes plugins\BumShade.ini; this hands its values to ReShade, and writes back
// what the keys F12 and Shift+F12 changed. Uses ReShade's own add-on interface.
namespace control {
void SetFolder(const wchar_t* game);          // ends in a backslash
void PrepareConfig();                         // before ReShade is loaded
bool Connect(HMODULE self, HMODULE reshade);
}
