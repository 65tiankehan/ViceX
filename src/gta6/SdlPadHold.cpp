#include "gta6/SdlPadHold.h"

#include "gta6/ImportSlots.h"
#include "gta6/Log.h"
#include "gta6/XInputPadHold.h"

#include <windows.h>
#include <xinput.h>

#include <cstring>

namespace vicex::gta6 {

namespace {

// SDL_GetGamepadButton(gamepad, button), from SDL3's SDL_gamepad.h.
using GetButtonFn = bool (*)(void*, int);

std::atomic<GetButtonFn> g_original{nullptr};
void** g_slot = nullptr;

constexpr unsigned long long kHoldMs = 300;  // as XInputPadHold
constexpr DWORD kLeaveHookMs = 50;

// SDL's buttons, by place, as XInput's. 0: not one of the menu's.
constexpr std::uint16_t XboxButton(int sdl) {
    switch (sdl) {
        case 0: return XINPUT_GAMEPAD_A;
        case 1: return XINPUT_GAMEPAD_B;
        case 2: return XINPUT_GAMEPAD_X;
        case 9: return XINPUT_GAMEPAD_LEFT_SHOULDER;
        case 10: return XINPUT_GAMEPAD_RIGHT_SHOULDER;
        case 11: return XINPUT_GAMEPAD_DPAD_UP;
        case 12: return XINPUT_GAMEPAD_DPAD_DOWN;
        case 13: return XINPUT_GAMEPAD_DPAD_LEFT;
        case 14: return XINPUT_GAMEPAD_DPAD_RIGHT;
        default: return 0;
    }
}

// Per controller: the menu's buttons still down since the menu let it go. SDL
// belongs to one of the host's threads, so one call comes at a time; the
// atomics are for the next one, should a host ask from two.
struct Sticky {
    std::atomic<void*> gamepad{nullptr};
    std::atomic<std::uint16_t> buttons{0};
};
Sticky g_sticky[8];
std::atomic<std::uint32_t> g_anySticky{0};  // one bit for each of g_sticky

int PlaceOf(void* gamepad) {
    for (int i = 0; i < 8; ++i) {
        void* expected = g_sticky[i].gamepad.load(std::memory_order_relaxed);
        if (expected == gamepad) return i;
        if (expected == nullptr && g_sticky[i].gamepad.compare_exchange_strong(expected, gamepad)) return i;
    }
    return -1;
}

}  // namespace

std::atomic<unsigned long long> SdlPadHold::asked_{0};

bool SdlPadHold::Hooked(void* gamepad, int button) {
    const GetButtonFn original = g_original.load(std::memory_order_acquire);
    if (original == nullptr) return false;
    const bool down = original(gamepad, button);
    const std::uint16_t bit = XboxButton(button);
    if (bit == 0) return down;
    const unsigned long long asked = asked_.load(std::memory_order_acquire);
    const bool holding = asked != 0 && GetTickCount64() - asked < kHoldMs;
    if (!holding && g_anySticky.load(std::memory_order_relaxed) == 0) return down;
    const int place = PlaceOf(gamepad);
    if (place < 0) return holding ? false : down;
    std::uint16_t all = g_sticky[place].buttons.load(std::memory_order_relaxed);
    // This one button, as PadButtonsForGame does them all.
    std::uint16_t mine = static_cast<std::uint16_t>(all & bit);
    const std::uint16_t seen = PadButtonsForGame(down ? bit : std::uint16_t{0}, holding, mine);
    all = static_cast<std::uint16_t>((all & ~bit) | mine);
    g_sticky[place].buttons.store(all, std::memory_order_relaxed);
    if (all != 0) g_anySticky.fetch_or(1u << place, std::memory_order_relaxed);
    else g_anySticky.fetch_and(~(1u << place), std::memory_order_relaxed);
    return seen != 0;
}

void** SdlPadHold::SlotOf(const void* exported) {
    const auto* const code = static_cast<const std::uint8_t*>(exported);
    if (code == nullptr) return nullptr;
    // jmp [rip + offset], with or without the prefix the compiler gives a tail call.
    const int start = code[0] == 0x48 ? 1 : 0;
    if (code[start] != 0xFF || code[start + 1] != 0x25) return nullptr;
    std::int32_t offset = 0;
    std::memcpy(&offset, code + start + 2, sizeof(offset));
    return reinterpret_cast<void**>(const_cast<std::uint8_t*>(code) + start + 6 + offset);
}

void SdlPadHold::HookSlot(void** slot) {
    void* const hook = reinterpret_cast<void*>(&Hooked);
    if (slot == nullptr || *slot == hook) return;
    g_original.store(reinterpret_cast<GetButtonFn>(*slot), std::memory_order_release);
    if (PointSlot(slot, hook)) g_slot = slot;
}

void SdlPadHold::MenuOpenThisFrame() {
    if (!install_ || gaveUp_) return;
    asked_.store(GetTickCount64(), std::memory_order_release);
    // SDL fills its table on the first call into it, which would drop a hook
    // put there before: looked at again while the menu is open.
    if (g_slot != nullptr) {
        HookSlot(g_slot);
        return;
    }
    const HMODULE sdl = GetModuleHandleW(L"SDL3.dll");
    if (sdl == nullptr) return;  // not there, or not yet
    void** const slot = SlotOf(reinterpret_cast<const void*>(GetProcAddress(sdl, "SDL_GetGamepadButton")));
    HMODULE owner = nullptr;
    const bool own = slot != nullptr &&
                     GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                        reinterpret_cast<const wchar_t*>(slot), &owner) &&
                     owner == sdl;
    if (own) HookSlot(slot);
    gaveUp_ = g_slot == nullptr;
    log::Write(gaveUp_ ? "Controller: this SDL3.dll has no table to go through; the game also sees the menu's buttons"
                       : "Controller: SDL's buttons go through ViceX; the menu's stay away from the game while it's open");
}

bool SdlPadHold::Installed() const { return g_slot != nullptr; }

SdlPadHold::~SdlPadHold() {
    asked_.store(0, std::memory_order_release);
    if (g_slot == nullptr) return;
    if (*g_slot == reinterpret_cast<void*>(&Hooked)) PointSlot(g_slot, reinterpret_cast<void*>(g_original.load()));
    g_slot = nullptr;
    log::Write("Controller: SDL's buttons given back");
    Sleep(kLeaveHookMs);  // as MenuKeyBlock: a host thread may still be in the hook
}

}  // namespace vicex::gta6
