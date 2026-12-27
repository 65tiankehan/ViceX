// PlayStation controllers' input reports: what's held in one, as an Xbox
// controller says it, and the same report without the buttons the menu took.
// Only bytes in, bytes out, for the tests; Pads.cpp reads the devices and
// HidPadHold.cpp the game's reads of them.
//
// The layouts are the ones Linux's hid-playstation driver documents: sticks,
// two triggers and three bytes of buttons, in one order or another and some
// bytes in, by controller and cable. Over Bluetooth a controller sends a short
// report until a program asks for the full one; both are read, and ViceX never
// asks, so it changes nothing for the game.
#pragma once

#include <windows.h>
#include <xinput.h>

#include <cstddef>
#include <cstdint>

namespace vicex::gta6::sony {

enum class Kind { None, DualShock4, DualSense };

constexpr std::uint16_t kVendor = 0x054C;
constexpr std::uint16_t kWirelessAdapter = 0x0BA0;  // the DualShock 4's, which reports with no controller too

constexpr Kind KindOf(std::uint16_t vendor, std::uint16_t product) {
    if (vendor != kVendor) return Kind::None;
    switch (product) {
        case 0x05C4:
        case 0x09CC:
        case kWirelessAdapter: return Kind::DualShock4;
        case 0x0CE6:
        case 0x0DF2: return Kind::DualSense;  // the second, the Edge
        default: return Kind::None;
    }
}

// The input reports' size, as Windows gives it, says how it's connected.
constexpr std::size_t kUsbReport = 64;
constexpr std::size_t kDualSenseBluetoothReport = 78;
constexpr std::size_t kDualShock4BluetoothReport = 547;
constexpr bool IsReportSize(std::size_t size) {
    return size == kUsbReport || size == kDualSenseBluetoothReport || size == kDualShock4BluetoothReport;
}

struct Layout {
    std::size_t sticks = 0, triggers = 0, buttons = 0;  // where each starts; sticks 0: not a report of buttons
    bool full = true;  // sent all the time, so silence means the controller is gone
};

constexpr Layout LayoutOf(Kind kind, std::uint8_t report, bool bluetooth) {
    if (kind == Kind::DualSense) {
        if (report == 0x01 && !bluetooth) return {1, 5, 8, true};
        if (report == 0x01) return {1, 8, 5, false};
        if (report == 0x31 && bluetooth) return {2, 6, 9, true};
    } else if (kind == Kind::DualShock4) {
        if (report == 0x01) return {1, 8, 5, !bluetooth};
        if (report == 0x11) return {3, 10, 7, true};
    }
    return {};
}

// The D-pad: 0 up and on clockwise by eighths, 8 let go.
constexpr std::uint8_t kHatLetGo = 8;
constexpr WORD FromHat(std::uint8_t hat) {
    constexpr WORD kUp = XINPUT_GAMEPAD_DPAD_UP, kDown = XINPUT_GAMEPAD_DPAD_DOWN, kLeft = XINPUT_GAMEPAD_DPAD_LEFT, kRight = XINPUT_GAMEPAD_DPAD_RIGHT;
    constexpr WORD kHats[] = {kUp, kUp | kRight, kRight, kRight | kDown, kDown, kDown | kLeft, kLeft, kLeft | kUp};
    return hat < 8 ? kHats[hat] : WORD{0};
}
constexpr std::uint8_t ToHat(WORD buttons) {
    constexpr WORD kPad = XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT;
    for (std::uint8_t hat = 0; hat < 8; ++hat) {
        if (FromHat(hat) == (buttons & kPad)) return hat;
    }
    return kHatLetGo;
}

struct Button {
    std::size_t byte;
    std::uint8_t bit;
    WORD xbox;
};
constexpr Button kButtons[] = {
    {0, 0x10, XINPUT_GAMEPAD_X},              // square
    {0, 0x20, XINPUT_GAMEPAD_A},              // cross
    {0, 0x40, XINPUT_GAMEPAD_B},              // circle
    {0, 0x80, XINPUT_GAMEPAD_Y},              // triangle
    {1, 0x01, XINPUT_GAMEPAD_LEFT_SHOULDER},  // L1
    {1, 0x02, XINPUT_GAMEPAD_RIGHT_SHOULDER},
    {1, 0x10, XINPUT_GAMEPAD_BACK},  // share, create
    {1, 0x20, XINPUT_GAMEPAD_START},
    {1, 0x40, XINPUT_GAMEPAD_LEFT_THUMB},  // L3
    {1, 0x80, XINPUT_GAMEPAD_RIGHT_THUMB},
};

// 0 to 255, down and right the high end, to an Xbox stick's range, up and right the high end.
constexpr SHORT Axis(std::uint8_t value) { return static_cast<SHORT>(value * 257 - 32768); }

inline WORD ButtonsIn(const std::uint8_t* bytes) {
    WORD held = FromHat(bytes[0] & 0x0F);
    for (const Button& button : kButtons) {
        if ((bytes[button.byte] & button.bit) != 0) held |= button.xbox;
    }
    return held;
}

// What a report says is held; false for one of another kind. `adapter`: it
// came through the wireless adapter, which says when no controller is on.
inline bool Read(Kind kind, bool bluetooth, bool adapter, const std::uint8_t* report, std::size_t size, XINPUT_GAMEPAD& pad, bool* full = nullptr) {
    if (report == nullptr || size == 0) return false;
    const Layout at = LayoutOf(kind, report[0], bluetooth);
    if (at.sticks == 0 || size < at.sticks + 4 || size < at.triggers + 2 || size < at.buttons + 3) return false;
    if (full != nullptr) *full = at.full;
    pad = {};
    if (adapter && size > 31 && (report[31] & 0x04) != 0) return true;
    pad.wButtons = ButtonsIn(report + at.buttons);
    pad.bLeftTrigger = report[at.triggers];
    pad.bRightTrigger = report[at.triggers + 1];
    pad.sThumbLX = Axis(report[at.sticks]);
    pad.sThumbLY = Axis(static_cast<std::uint8_t>(255 - report[at.sticks + 1]));
    pad.sThumbRX = Axis(report[at.sticks + 2]);
    pad.sThumbRY = Axis(static_cast<std::uint8_t>(255 - report[at.sticks + 3]));
    return true;
}

// The buttons of a report through `change` (what's held in, what the game may
// see out) and back into it. The sticks, the triggers and the rest stay.
template <typename Change>
bool Rewrite(Kind kind, bool bluetooth, std::uint8_t* report, std::size_t size, Change change) {
    if (report == nullptr || size == 0) return false;
    const Layout at = LayoutOf(kind, report[0], bluetooth);
    if (at.sticks == 0 || size < at.buttons + 3) return false;
    std::uint8_t* const bytes = report + at.buttons;
    const WORD held = ButtonsIn(bytes);
    const WORD left = change(held);
    if (left == held) return true;
    bytes[0] = static_cast<std::uint8_t>((bytes[0] & 0xF0) | ToHat(left));
    for (const Button& button : kButtons) {
        if ((left & button.xbox) == 0) bytes[button.byte] = static_cast<std::uint8_t>(bytes[button.byte] & ~button.bit);
    }
    return true;
}

}  // namespace vicex::gta6::sony
