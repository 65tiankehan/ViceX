// A game function whose start the host has replaced with a jump to its own
// code. LarpMoreBetter does it to the game's lock (a faster one with the same
// job) and to PLAYER_PED_ID's handler (it looks where the player is, then runs
// the game's), both before the mods are loaded: its public source,
// crates/larp-loader/src/detour.rs. ViceX used to see other bytes than the
// game's there and leave everything that needs them off (docs/v2/09-defects.md,
// D-012).
//
// What the host puts there: jmp rel32, int3 over what's left of the last
// instruction, and the game's own bytes from there on. The jump leads to the
// host's code, or to a jmp [rip+d]: with its address right behind (d = 0), or
// in a table of the converted game's, as LarpMoreBetter's native engine has it
// (from 0.9 on: its public source, tools/scarlett-gut/src/patcher.rs).
//
// Only the host's own modules count. Another mod's jump may be taken back or
// its code unloaded at any time, so ViceX never builds on one.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "gta6/GameMemory.h"

namespace vicex::gta6 {

constexpr std::size_t kJumpSize = 5;

struct HostJump {
    std::uintptr_t first = 0;  // where the jump at the function's start goes
    std::uintptr_t code = 0;   // the code it ends in
};

// The jump at `at`, followed; all zeros when there's none.
inline HostJump ReadJump(std::uintptr_t at) {
    std::uint8_t start[kJumpSize] = {};
    if (ReadMemory(at, start, sizeof(start)) != sizeof(start) || start[0] != 0xE9) return {};
    std::int32_t rel = 0;
    std::memcpy(&rel, start + 1, sizeof(rel));
    HostJump jump;
    jump.first = jump.code = at + kJumpSize + static_cast<std::uintptr_t>(static_cast<std::intptr_t>(rel));
    std::uint8_t relay[6] = {};
    if (ReadMemory(jump.first, relay, sizeof(relay)) == sizeof(relay) && relay[0] == 0xFF && relay[1] == 0x25) {
        std::memcpy(&rel, relay + 2, sizeof(rel));
        const std::uintptr_t cell = jump.first + sizeof(relay) + static_cast<std::uintptr_t>(static_cast<std::intptr_t>(rel));
        std::uintptr_t code = 0;
        if (ReadMemory(cell, &code, sizeof(code)) == sizeof(code)) jump.code = code;
    }
    return jump;
}

// How many of a function's first bytes a jump there takes: its own and the
// int3 after it. 0 when `code` doesn't start with one.
inline std::size_t JumpTakes(const std::uint8_t* code, std::size_t size) {
    if (size < kJumpSize || code[0] != 0xE9) return 0;
    std::size_t end = kJumpSize;
    while (end < size && code[end] == 0xCC) ++end;
    return end;
}

}  // namespace vicex::gta6
