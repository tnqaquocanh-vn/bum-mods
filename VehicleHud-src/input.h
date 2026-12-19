// Gives the settings panel its keys and the mouse while it is open.
//
// The runner does not wait for window messages: it asks Windows which keys are down
// (arrows = D-pad, Enter = A, left button = trigger) and reads the raw mouse for the
// camera. So the runner's own imports of those few functions are pointed here. With the
// panel closed every call goes straight through; other keys (WASD...) always do.
#pragma once

namespace input {

struct Mouse {
    bool ok = false;       // the game window is in front
    float x = 0, y = 0;    // 0..1 across the window
    bool down = false;     // left button
    bool shown = false;    // Windows already draws a pointer
};

void Hold(bool on);        // call with on = true when the panel opens
Mouse Read();
void Remove();             // puts everything back, for shutdown

} // namespace input
