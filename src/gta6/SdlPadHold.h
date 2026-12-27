// Keeps the controller's menu buttons away from the game while ViceX's menu is
// open, in the hosts that read controllers through SDL (SDL3.dll beside them:
// VODKA, larp and the builds made from it), where XInputPadHold has nothing to
// hold: the host asks SDL, and SDL asks Windows.
//
// The host finds SDL_GetGamepadButton with GetProcAddress, so it has no import
// slot to swap. SDL's own way in is one, though: each of its exports only jumps
// through a table in SDL's data, there so that a program can be given another
// SDL. This swaps that one entry for a function that asks the real one and says
// "let go" for the menu's buttons (the D-pad, A, B, X, LB and RB) while the menu
// is open, and for one still down when it closes until it's let go. SDL's code
// isn't touched, and an SDL built without that table is left alone.
#pragma once

#include <atomic>
#include <cstdint>

namespace vicex::gta6 {

class SdlPadHold {
public:
    explicit SdlPadHold(bool install) : install_(install) {}
    ~SdlPadHold();
    SdlPadHold(const SdlPadHold&) = delete;
    SdlPadHold& operator=(const SdlPadHold&) = delete;

    // While the menu is open, every frame: hooks SDL the first time it's there.
    void MenuOpenThisFrame();
    bool Installed() const;

    // The table entry an export of this shape jumps through; null for any other code.
    static void** SlotOf(const void* exported);
    // For the tests: any slot, as if SDL's.
    void HookSlot(void** slot);

private:
    static bool Hooked(void* gamepad, int button);

    bool install_;
    bool gaveUp_ = false;
    static std::atomic<unsigned long long> asked_;  // GetTickCount64 of the last ask, as in XInputPadHold
};

}  // namespace vicex::gta6
