// The machine code of ViceX's script hook (GameActions::InstallScriptHook), apart
// so the tests can run it.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace vicex::gta6 {

// The displacement at `at` that takes the instruction ending at `next` to `target`, all in the stub.
inline void PutRel(std::uint8_t* stub, std::size_t at, std::size_t next, std::size_t target) {
    const std::int32_t rel = static_cast<std::int32_t>(static_cast<std::int64_t>(target) - static_cast<std::int64_t>(next));
    std::memcpy(stub + at, &rel, sizeof(rel));
}

// The script hook's stub: saves the handler's argument, calls ViceX through
// a slot (cleared when ViceX stops), then runs the seven bytes the jump
// replaced (push rsi; push rdi; push rbx; sub rsp,30h) and goes back. Where
// the host's jump was there first (`chained`), it goes where that one went.
constexpr std::size_t kScriptCallSlot = 0x80;
constexpr std::size_t kScriptBackSlot = 0x88;
constexpr std::uint8_t kPlayerPedStart[] = {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30};

inline void WriteScriptStub(std::uint8_t* s, bool chained) {
    std::memset(s, 0xCC, 0x80);
    // push rcx; sub rsp,20h; mov rax,[call]; test rax,rax; jz +2; call rax; add rsp,20h; pop rcx
    const std::uint8_t call[] = {0x51, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x05, 0, 0, 0, 0, 0x48, 0x85, 0xC0,
                                 0x74, 0x02, 0xFF, 0xD0, 0x48, 0x83, 0xC4, 0x20, 0x59};
    std::memcpy(s, call, sizeof(call));
    PutRel(s, 8, 12, kScriptCallSlot);
    std::size_t at = sizeof(call);
    if (!chained) {
        std::memcpy(s + at, kPlayerPedStart, sizeof(kPlayerPedStart));
        at += sizeof(kPlayerPedStart);
    }
    // jmp [back]
    s[at] = 0xFF;
    s[at + 1] = 0x25;
    PutRel(s, at + 2, at + 6, kScriptBackSlot);
}

}  // namespace vicex::gta6
