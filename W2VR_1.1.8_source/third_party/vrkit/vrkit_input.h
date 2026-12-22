// vrkit - controller / keyboard input for the in-game menu.
//  - Reads the gamepad through XInput (through the original functions, so it still works while the game's
//    view of the pad is blocked) and the keyboard through GetAsyncKeyState.
//  - Hooks the game's XInputGetState / XInputGetStateEx (xinput1_4, xinput1_3, xinput9_1_0) so that while
//    the menu is open (and until the open/close chord is released; the chord buttons are also hidden from
//    the game while they are held together) the game sees a neutral pad.
// Requires MinHook to be initialised by the host (MH_Initialize) before InstallHooks().
#pragma once
#include <cstdint>

namespace vrkit { namespace input {

enum Button : uint32_t {
    Up = 1, Down = 2, Left = 4, Right = 8, Accept = 16, Back = 32, PagePrev = 64, PageNext = 128, Reset = 256, Toggle = 512, Clear = 1024
};

struct Settings {
    // Open / close chord: hold every button in chordButtons (XINPUT_GAMEPAD_* mask) for chordHoldMs.
    // Default L3 + R3 (both stick clicks). Set chordTriggers to use LT + RT instead (chordButtons = 0)
    // or in addition.
    unsigned short chordButtons = 0x0040 | 0x0080;   // XINPUT_GAMEPAD_LEFT_THUMB | XINPUT_GAMEPAD_RIGHT_THUMB
    bool chordTriggers = false;
    int chordTriggerMask = 0;   // set by SetToggle: bit 0 LT, bit 1 RT must be held too (0: chordTriggers decides, both)
    int chordHoldMs = 300;
    int keyboardToggleVk = 0x2D;// VK_INSERT
    float triggerThreshold = 0.6f;
};

void Configure(const Settings& s);
bool InstallHooks();            // hook the game's XInput (call once after the game loaded its xinput DLL; safe to repeat)
void SetBlocking(bool block);
bool IsBlockingGame();
// the open / close binding, changeable at run time (keyboard key: 0 = none; pad chord buttons; triggers = LT + RT)
void SetToggle(int vk, unsigned short buttons, int triggerMask);   // triggerMask: bit 0 LT, bit 1 RT
void Report(char* out, int n);   // diagnostics: the game's XInput reads since the last call   // game sees a neutral pad while true (plus until the chord is released)
// Poll once per frame. Returns newly pressed buttons (with auto-repeat for Up/Down/Left/Right when held);
// Toggle is set when the chord was held long enough or the keyboard toggle key was pressed.
uint32_t Poll();

// Host-provided pad (optional). With a reader set, vrkit installs no XInput hooks and reads the pad only through
// reader(0, ...): the host picks the pad (any slot, or a non-XInput controller) and applies GameFilter() to what the
// game sees. Use when the host is itself the game's XInput DLL (a proxy), where hooking by module name is ambiguous.
typedef unsigned long (__stdcall* PadReader)(unsigned long user, void* xinputState);
void SetPadReader(PadReader reader);
unsigned long GameFilter(unsigned long result, unsigned long user, void* xinputState);   // the menu / chord blocking

} } // namespace vrkit::input
