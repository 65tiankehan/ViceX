// Keeps a PlayStation controller's menu buttons away from the game while
// ViceX's menu is open, in the hosts that read those controllers from the
// device themselves (VODKA, larp and the builds made from it): neither
// XInputPadHold nor SdlPadHold is on that way.
//
// The host asks Windows for a report with ReadFile and collects it with
// GetOverlappedResult(Ex). This swaps those imports of the host's program: the
// first notes where the report will be written, the others, once it's there,
// take the menu's buttons out of it (SonyPad.h). With the menu closed and
// nothing still held from it, all three go straight on.
//
// The same functions read the game's files, so nothing is changed unless it's
// sure: the read has the exact size of a controller's report, Windows says
// right then that what's being read is a PlayStation controller, and the bytes
// are a report of buttons.
#pragma once

#include <windows.h>

#include <atomic>

namespace vicex::gta6 {

class HidPadHold {
public:
    explicit HidPadHold(bool install);
    ~HidPadHold();
    HidPadHold(const HidPadHold&) = delete;
    HidPadHold& operator=(const HidPadHold&) = delete;

    void MenuOpenThisFrame();
    bool Installed() const;

    // Whether `file` is a PlayStation controller; the tests put their own.
    using Asks = bool (*)(HANDLE file, unsigned short& vendor, unsigned short& product);
    static Asks asks;

private:
    static BOOL WINAPI Read(HANDLE file, LPVOID to, DWORD size, LPDWORD got, LPOVERLAPPED wait);
    static BOOL WINAPI Result(HANDLE file, LPOVERLAPPED wait, LPDWORD got, BOOL block);
    static BOOL WINAPI ResultEx(HANDLE file, LPOVERLAPPED wait, LPDWORD got, DWORD ms, BOOL alertable);
    static bool Busy();
    // The read `wait` stands for ended with `got` bytes; 0, it failed.
    static void Over(HANDLE file, LPOVERLAPPED wait, DWORD got);

    static std::atomic<unsigned long long> asked_;  // GetTickCount64 of the last ask, as in XInputPadHold
};

}  // namespace vicex::gta6
