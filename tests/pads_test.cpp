// The controllers: PlayStation reports read and rewritten (src/gta6/SonyPad.h),
// all controllers as one (src/gta6/Pads.cpp), and the menu's buttons kept from
// the game in SDL (src/gta6/SdlPadHold.cpp) and in the host's own reads of a
// PlayStation controller (src/gta6/HidPadHold.cpp).
//
//   pads_test [<SDL3.dll>]
//
// No controller is needed: the reports are written here by their documented
// layout, a pipe stands for the device and a jump of our own for SDL's export.
// With a real SDL3.dll, its own table is hooked and put back too.
#include <windows.h>
#include <xinput.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "gta6/HidPadHold.h"
#include "gta6/Pads.h"
#include "gta6/SdlPadHold.h"
#include "gta6/SonyPad.h"

namespace {

int g_failures = 0;

void Check(bool ok, const std::string& what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++g_failures;
}

using namespace vicex::gta6;
using sony::Kind;

struct Case {
    const char* name;
    Kind kind;
    bool bluetooth;
    std::uint8_t id;
    std::size_t size, sticks, triggers, buttons;
};
constexpr Case kCases[] = {
    {"PS4 by cable", Kind::DualShock4, false, 0x01, 64, 1, 8, 5},
    {"PS4 by Bluetooth, short", Kind::DualShock4, true, 0x01, 547, 1, 8, 5},
    {"PS4 by Bluetooth, full", Kind::DualShock4, true, 0x11, 547, 3, 10, 7},
    {"PS5 by cable", Kind::DualSense, false, 0x01, 64, 1, 5, 8},
    {"PS5 by Bluetooth, short", Kind::DualSense, true, 0x01, 78, 1, 8, 5},
    {"PS5 by Bluetooth, full", Kind::DualSense, true, 0x31, 78, 2, 6, 9},
};

// A report at rest: sticks centred, the D-pad let go.
std::vector<std::uint8_t> Rest(const Case& c) {
    std::vector<std::uint8_t> report(c.size, 0);
    report[0] = c.id;
    for (int i = 0; i < 4; ++i) report[c.sticks + static_cast<std::size_t>(i)] = 128;
    report[c.buttons] = 0x08;
    return report;
}

void TestReports() {
    Check(sony::KindOf(0x054C, 0x05C4) == Kind::DualShock4 && sony::KindOf(0x054C, 0x09CC) == Kind::DualShock4 &&
              sony::KindOf(0x054C, 0x0CE6) == Kind::DualSense && sony::KindOf(0x054C, 0x0DF2) == Kind::DualSense,
          "PS4 (both), PS5 and Edge controllers are known");
    Check(sony::KindOf(0x054C, 0x0268) == Kind::None && sony::KindOf(0x045E, 0x0CE6) == Kind::None, "a PS3 one and other makers' aren't taken for them");

    for (const Case& c : kCases) {
        const std::string name = c.name;
        XINPUT_GAMEPAD pad{};
        auto report = Rest(c);
        Check(sony::Read(c.kind, c.bluetooth, false, report.data(), report.size(), pad) && pad.wButtons == 0 &&
                  std::abs(pad.sThumbLX) < 300 && std::abs(pad.sThumbLY) < 300 && pad.bLeftTrigger == 0,
              name + ": at rest, nothing is held");

        // Right on the D-pad with R1: what opens the menu.
        report[c.buttons] = 0x02;
        report[c.buttons + 1] = 0x02;
        sony::Read(c.kind, c.bluetooth, false, report.data(), report.size(), pad);
        Check(pad.wButtons == (XINPUT_GAMEPAD_DPAD_RIGHT | XINPUT_GAMEPAD_RIGHT_SHOULDER), name + ": R1 + right is RB + right");

        struct Face {
            std::uint8_t bit;
            WORD xbox;
        };
        const Face faces[] = {
            {0x10, XINPUT_GAMEPAD_X}, {0x20, XINPUT_GAMEPAD_A}, {0x40, XINPUT_GAMEPAD_B}, {0x80, XINPUT_GAMEPAD_Y}};
        bool same = true;
        for (const auto& [bit, xbox] : faces) {
            report = Rest(c);
            report[c.buttons] |= bit;
            sony::Read(c.kind, c.bluetooth, false, report.data(), report.size(), pad);
            same = same && pad.wButtons == xbox;
        }
        Check(same, name + ": square, cross, circle and triangle are X, A, B and Y");

        report = Rest(c);
        report[c.buttons + 1] = 0x40 | 0x80;
        report[c.sticks] = 255;
        report[c.sticks + 1] = 0;
        report[c.sticks + 2] = 0;
        report[c.sticks + 3] = 255;
        report[c.triggers] = 200;
        report[c.triggers + 1] = 10;
        sony::Read(c.kind, c.bluetooth, false, report.data(), report.size(), pad);
        Check(pad.wButtons == (XINPUT_GAMEPAD_LEFT_THUMB | XINPUT_GAMEPAD_RIGHT_THUMB) && pad.sThumbLX == 32767 && pad.sThumbLY == 32767 &&
                  pad.sThumbRX == -32768 && pad.sThumbRY == -32768 && pad.bLeftTrigger == 200 && pad.bRightTrigger == 10,
              name + ": both sticks pressed, their directions and the triggers");

        // The menu took cross and down; triangle, the stick and the trigger are the game's.
        report = Rest(c);
        report[c.buttons] = static_cast<std::uint8_t>(0x04 | 0x20 | 0x80);
        report[c.sticks] = 10;
        report[c.triggers] = 99;
        const auto before = report;
        const bool done = sony::Rewrite(c.kind, c.bluetooth, report.data(), report.size(), [](WORD held) {
            return static_cast<WORD>(held & ~(XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_DPAD_DOWN));
        });
        auto wanted = before;
        wanted[c.buttons] = 0x80 | 0x08;
        Check(done && report == wanted, name + ": only the menu's buttons go from a report");
    }

    XINPUT_GAMEPAD pad{};
    auto adapter = Rest(kCases[0]);
    adapter[5] = 0x28;
    adapter[31] = 0x04;
    Check(sony::Read(Kind::DualShock4, false, true, adapter.data(), adapter.size(), pad) && pad.wButtons == 0, "the wireless adapter with no controller holds nothing");
    std::uint8_t other[64] = {0x05, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    Check(!sony::Read(Kind::DualSense, false, false, other, sizeof(other), pad), "a report of another kind isn't read");
    Check(!sony::Read(Kind::DualSense, true, false, other, 0, pad) && !sony::Read(Kind::DualSense, false, false, adapter.data(), 6, pad), "nor an empty or a cut one");
}

void TestTogether() {
    XINPUT_GAMEPAD all{};
    all.wButtons = XINPUT_GAMEPAD_A;
    all.sThumbLX = 20000;
    all.bLeftTrigger = 50;
    XINPUT_GAMEPAD more{};
    more.wButtons = XINPUT_GAMEPAD_B;
    more.sThumbLX = -300;
    more.sThumbRY = -32768;
    more.sThumbRX = -32768;
    more.bLeftTrigger = 20;
    more.bRightTrigger = 255;
    Pads::Merge(all, more);
    Check(all.wButtons == (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B) && all.sThumbLX == 20000 && all.sThumbRY == -32768 && all.bLeftTrigger == 50 && all.bRightTrigger == 255,
          "two controllers count as one, and one at rest doesn't pull the other's stick");

    Pads pads;
    LARGE_INTEGER rate{}, from{}, to{};
    QueryPerformanceFrequency(&rate);
    pads.Poll();  // the first one looks for the devices
    QueryPerformanceCounter(&from);
    constexpr int kFrames = 2000;
    for (int i = 0; i < kFrames; ++i) pads.Poll();
    QueryPerformanceCounter(&to);
    const double each = 1e6 * static_cast<double>(to.QuadPart - from.QuadPart) / static_cast<double>(rate.QuadPart) / kFrames;
    XINPUT_GAMEPAD now{};
    std::printf("      this PC: %s connected; %.2f microseconds a frame\n", pads.Now(now) ? "a controller" : "no controller", each);
    Check(each < 200.0, "looking at the controllers costs next to nothing");
    pads.Rest();
    Check(!pads.Now(now) && now.wButtons == 0, "with the game behind, nothing is held");
}

// ---------- SDL ----------

std::uint32_t g_sdlHeld = 0;  // one bit for each SDL button
bool FakeGetButton(void*, int button) { return (g_sdlHeld >> button & 1) != 0; }
using GetButton = bool (*)(void*, int);

void TestSdl() {
    // An export as SDL's: jmp [table entry], the entry in data beside it.
    auto* const page = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    auto** const entry = reinterpret_cast<void**>(page + 1024);
    *entry = reinterpret_cast<void*>(&FakeGetButton);
    const std::uint8_t jump[] = {0x48, 0xFF, 0x25};
    std::memcpy(page, jump, sizeof(jump));
    const std::int32_t offset = 1024 - 7;
    std::memcpy(page + 3, &offset, sizeof(offset));
    const std::uint8_t other[] = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x57};
    Check(SdlPadHold::SlotOf(page) == entry && SdlPadHold::SlotOf(page + 1) == entry, "the table entry behind an export is found, with and without the prefix");
    Check(SdlPadHold::SlotOf(other) == nullptr && SdlPadHold::SlotOf(nullptr) == nullptr, "an export with code of its own is left alone");

    const auto ask = reinterpret_cast<GetButton>(page);
    int pad = 0;
    constexpr int kA = 0, kB = 1, kY = 3, kRb = 10, kDown = 12;
    {
        SdlPadHold hold(true);
        hold.HookSlot(entry);
        g_sdlHeld = 1u << kA | 1u << kY | 1u << kDown;
        Check(ask(&pad, kA) && ask(&pad, kY) && ask(&pad, kDown) && !ask(&pad, kB), "with the menu closed the game sees every button");
        hold.MenuOpenThisFrame();
        g_sdlHeld |= 1u << kRb;
        Check(!ask(&pad, kA) && !ask(&pad, kDown) && !ask(&pad, kRb) && ask(&pad, kY), "with it open, none of the menu's and the rest as they are");
        g_sdlHeld = 1u << kB;
        Check(!ask(&pad, kB) && !ask(&pad, kA) && !ask(&pad, kDown) && !ask(&pad, kRb), "nor the B that closes it");
        Sleep(400);
        Check(!ask(&pad, kB), "which stays hidden while it's still down");
        g_sdlHeld = 0;
        Check(!ask(&pad, kB), "let go,");
        g_sdlHeld = 1u << kB;
        Check(ask(&pad, kB), "the next press reaches the game");
        *entry = reinterpret_cast<void*>(&FakeGetButton);  // SDL filling its table over the hook
        hold.MenuOpenThisFrame();
        Check(!ask(&pad, kB), "a hook written over is put back while the menu is open");
    }
    Check(*entry == reinterpret_cast<void*>(&FakeGetButton), "and SDL's own function is given back at the end");
    VirtualFree(page, 0, MEM_RELEASE);
}

void TestRealSdl(const char* path) {
    const HMODULE sdl = LoadLibraryA(path);
    Check(sdl != nullptr, std::string("loaded ") + path);
    if (sdl == nullptr) return;
    const auto ask = reinterpret_cast<GetButton>(GetProcAddress(sdl, "SDL_GetGamepadButton"));
    void** const slot = SdlPadHold::SlotOf(reinterpret_cast<const void*>(ask));
    Check(ask != nullptr && slot != nullptr, "its export goes through a table");
    if (slot == nullptr) return;
    ask(nullptr, 0);  // SDL fills the table on its first call
    void* const real = *slot;
    {
        SdlPadHold hold(true);
        hold.MenuOpenThisFrame();
        Check(hold.Installed() && *slot != real, "ViceX finds it and is in it");
        Check(!ask(nullptr, 0) && !ask(nullptr, 3), "asked about no controller, it still says no");
    }
    Check(*slot == real, "and the real function is back at the end");
}

// ---------- The host's own reads ----------

HANDLE g_device = nullptr;
bool AskTest(HANDLE file, unsigned short& vendor, unsigned short& product) {
    if (file != g_device) return false;
    vendor = 0x054C;
    product = 0x0CE6;
    return true;
}

// As the hosts read a controller: a read that waits, then its result.
struct Reader {
    HANDLE file;
    OVERLAPPED wait{};
    std::uint8_t report[64] = {};
    explicit Reader(HANDLE from) : file(from) { wait.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr); }
    ~Reader() { CloseHandle(wait.hEvent); }
    bool Start() {
        std::memset(report, 0, sizeof(report));
        return ReadFile(file, report, sizeof(report), nullptr, &wait) || GetLastError() == ERROR_IO_PENDING;
    }
    DWORD End() {
        DWORD got = 0;
        return GetOverlappedResultEx(file, &wait, &got, 500, FALSE) ? got : 0;
    }
};

void TestHostReads() {
    const Case& ps5 = kCases[3];
    const wchar_t* const name = L"\\\\.\\pipe\\vicex-pads-test";
    const HANDLE out = CreateNamedPipeW(name, PIPE_ACCESS_OUTBOUND, PIPE_TYPE_MESSAGE, 1, 4096, 4096, 0, nullptr);
    g_device = CreateFileW(name, GENERIC_READ | FILE_WRITE_ATTRIBUTES, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    DWORD mode = PIPE_READMODE_MESSAGE;
    SetNamedPipeHandleState(g_device, &mode, nullptr, nullptr);
    const auto send = [&](std::uint8_t first, std::uint8_t second) {
        auto report = Rest(ps5);
        report[ps5.buttons] = first;
        report[ps5.buttons + 1] = second;
        DWORD put = 0;
        WriteFile(out, report.data(), static_cast<DWORD>(report.size()), &put, nullptr);
        return report;
    };
    Reader pad(g_device);
    {
        HidPadHold off(false);
        Check(!off.Installed(), "a host with a trainer page is left alone");
    }
    {
        const auto windows = HidPadHold::asks;
        HidPadHold hold(true);
        Check(hold.Installed(), "the program's own reads are found");
        HidPadHold::asks = &AskTest;

        pad.Start();
        auto sent = send(0x22, 0x02);
        Check(pad.End() == 64 && std::memcmp(pad.report, sent.data(), 64) == 0, "with the menu closed a report arrives whole");

        hold.MenuOpenThisFrame();
        pad.Start();
        sent = send(0xA2, 0x32);  // right, cross and triangle; R1, share and options
        Check(pad.End() == 64 && pad.report[ps5.buttons] == 0x88 && pad.report[ps5.buttons + 1] == 0x30, "with it open, without the menu's buttons");
        send(0x48, 0x00);
        pad.Start();  // a report already there: the read is over at once
        Check(pad.End() == 64 && pad.report[ps5.buttons] == 0x08, "also when the report was already waiting");

        Sleep(400);
        pad.Start();
        send(0x48, 0x01);
        Check(pad.End() == 64 && pad.report[ps5.buttons] == 0x08 && pad.report[ps5.buttons + 1] == 0x01, "the circle that closed it stays hidden while it's down");
        pad.Start();
        send(0x08, 0x00);
        pad.End();
        pad.Start();
        send(0x48, 0x00);
        Check(pad.End() == 64 && pad.report[ps5.buttons] == 0x48, "and its next press reaches the game");

        hold.MenuOpenThisFrame();
        pad.Start();
        DWORD got = 0;
        Check(!GetOverlappedResultEx(g_device, &pad.wait, &got, 20, FALSE) && GetLastError() == WAIT_TIMEOUT, "a controller that says nothing times out as before");
        send(0x28, 0x00);
        Check(pad.End() == 64 && pad.report[ps5.buttons] == 0x08, "and its late report is held too");

        // A file of the game with the very same bytes and size.
        HidPadHold::asks = windows;
        wchar_t folder[MAX_PATH] = {}, path[MAX_PATH] = {};
        GetTempPathW(MAX_PATH, folder);
        GetTempFileNameW(folder, L"vcx", 0, path);
        const HANDLE file = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_FLAG_OVERLAPPED | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        auto bytes = Rest(ps5);
        bytes[ps5.buttons] = 0x22;
        bytes[ps5.buttons + 1] = 0x03;
        Reader disk(file);
        DWORD put = 0;
        if (!WriteFile(file, bytes.data(), 64, nullptr, &disk.wait)) GetOverlappedResult(file, &disk.wait, &put, TRUE);
        hold.MenuOpenThisFrame();
        disk.Start();
        Check(disk.End() == 64 && std::memcmp(disk.report, bytes.data(), 64) == 0, "a file read of the same size and bytes isn't touched");
        CloseHandle(file);

        LARGE_INTEGER rate{}, from{}, to{};
        QueryPerformanceFrequency(&rate);
        Sleep(400);
        // The hook's own cost, on a call that fails at once.
        constexpr int kCalls = 200000;
        OVERLAPPED none{};
        none.Internal = 0;
        QueryPerformanceCounter(&from);
        for (int i = 0; i < kCalls; ++i) {
            DWORD n = 0;
            GetOverlappedResult(g_device, &none, &n, FALSE);
        }
        QueryPerformanceCounter(&to);
        std::printf("      a call through the hook, menu closed: %.1f nanoseconds\n",
                    1e9 * static_cast<double>(to.QuadPart - from.QuadPart) / static_cast<double>(rate.QuadPart) / kCalls);
    }
    pad.Start();
    const auto sent = send(0x22, 0x02);
    Check(pad.End() == 64 && std::memcmp(pad.report, sent.data(), 64) == 0, "given back, a report arrives whole again");
    CloseHandle(g_device);
    CloseHandle(out);
}

}  // namespace

int main(int argc, char** argv) {
    TestReports();
    TestTogether();
    TestSdl();
    if (argc > 1) TestRealSdl(argv[1]);
    TestHostReads();
    std::printf("%s\n", g_failures == 0 ? "All good" : "FAILED");
    return g_failures == 0 ? 0 : 1;
}
