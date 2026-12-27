#include "gta6/HidPadHold.h"

#include "gta6/ImportSlots.h"
#include "gta6/Log.h"
#include "gta6/SonyPad.h"
#include "gta6/XInputPadHold.h"

#include <hidsdi.h>

#include <mutex>
#include <string>

namespace vicex::gta6 {

namespace {

using ReadFn = BOOL(WINAPI*)(HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
using ResultFn = BOOL(WINAPI*)(HANDLE, LPOVERLAPPED, LPDWORD, BOOL);
using ResultExFn = BOOL(WINAPI*)(HANDLE, LPOVERLAPPED, LPDWORD, DWORD, BOOL);
ReadFn g_read = nullptr;
ResultFn g_result = nullptr;
ResultExFn g_resultEx = nullptr;

constexpr int kMostSlots = 12;
struct Slot {
    void** at = nullptr;
    void* before = nullptr;
};
Slot g_slots[kMostSlots] = {};
int g_slotCount = 0;

constexpr unsigned long long kHoldMs = 300;  // as XInputPadHold
constexpr DWORD kLeaveHookMs = 50;

// Reads on their way that could be a controller's. A handful of controllers,
// one read each: a new one takes the oldest place.
struct Waiting {
    HANDLE file = nullptr;
    LPOVERLAPPED wait = nullptr;
    std::uint8_t* to = nullptr;
    DWORD size = 0;
};
constexpr int kMostPads = 8;
std::mutex g_mutex;  // only taken while the menu is open or a button is still held from it
Waiting g_waiting[kMostPads];
int g_nextWaiting = 0;
std::atomic<int> g_anyWaiting{0};  // how many of g_waiting are in use

// The host's calls inside a hook now: ViceX isn't unloaded under one.
std::atomic<int> g_inside{0};
struct Inside {
    Inside() { g_inside.fetch_add(1, std::memory_order_acq_rel); }
    ~Inside() { g_inside.fetch_sub(1, std::memory_order_acq_rel); }
};

// Per controller, the buttons still down since the menu let it go.
struct Sticky {
    HANDLE file = nullptr;
    std::uint16_t buttons = 0;
};
Sticky g_sticky[kMostPads];
int g_nextSticky = 0;
std::atomic<bool> g_anySticky{false};

bool IsKernel(const char* name) { return _stricmp(name, "kernel32.dll") == 0; }

bool AskWindows(HANDLE file, unsigned short& vendor, unsigned short& product) {
    HIDD_ATTRIBUTES is{};
    is.Size = sizeof(is);
    if (!HidD_GetAttributes(file, &is)) return false;
    vendor = is.VendorID;
    product = is.ProductID;
    return true;
}

}  // namespace

std::atomic<unsigned long long> HidPadHold::asked_{0};
HidPadHold::Asks HidPadHold::asks = &AskWindows;

bool HidPadHold::Busy() {
    if (g_anySticky.load(std::memory_order_relaxed)) return true;
    const unsigned long long asked = asked_.load(std::memory_order_acquire);
    return asked != 0 && GetTickCount64() - asked < kHoldMs;
}

BOOL WINAPI HidPadHold::Read(HANDLE file, LPVOID to, DWORD size, LPDWORD got, LPOVERLAPPED wait) {
    const Inside inside;
    bool noted = false;
    if (wait != nullptr && to != nullptr && sony::IsReportSize(size) && Busy()) {
        // Before the read starts: another thread could collect it at once.
        std::lock_guard<std::mutex> lock(g_mutex);
        Waiting* place = nullptr;
        for (Waiting& waiting : g_waiting) {
            if (waiting.wait == wait) place = &waiting;
        }
        if (place == nullptr) {
            place = &g_waiting[g_nextWaiting];
            g_nextWaiting = (g_nextWaiting + 1) % kMostPads;
        }
        if (place->wait == nullptr) g_anyWaiting.fetch_add(1, std::memory_order_acq_rel);
        *place = {file, wait, static_cast<std::uint8_t*>(to), size};
        noted = true;
    }
    const BOOL done = g_read(file, to, size, got, wait);
    if (noted && !done && GetLastError() != ERROR_IO_PENDING) Over(file, wait, 0);
    return done;
}

void HidPadHold::Over(HANDLE file, LPOVERLAPPED wait, DWORD got) {
    const DWORD error = GetLastError();  // the host's, not this one's calls'
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        Waiting read{};
        for (Waiting& waiting : g_waiting) {
            if (waiting.wait != wait || waiting.wait == nullptr) continue;
            read = waiting;
            waiting = {};
            g_anyWaiting.fetch_sub(1, std::memory_order_acq_rel);
        }
        unsigned short vendor = 0, product = 0;
        if (read.wait != nullptr && read.file == file && got > 0 && got <= read.size && asks(file, vendor, product)) {
            const sony::Kind kind = sony::KindOf(vendor, product);
            if (kind != sony::Kind::None) {
                Sticky* mine = nullptr;
                for (Sticky& sticky : g_sticky) {
                    if (sticky.file == file) mine = &sticky;
                }
                if (mine == nullptr) {
                    mine = &g_sticky[g_nextSticky];
                    g_nextSticky = (g_nextSticky + 1) % kMostPads;
                    *mine = {file, 0};
                }
                const unsigned long long asked = asked_.load(std::memory_order_acquire);
                const bool holding = asked != 0 && GetTickCount64() - asked < kHoldMs;
                sony::Rewrite(kind, read.size != sony::kUsbReport, read.to, got,
                              [&](WORD held) { return static_cast<WORD>(PadButtonsForGame(held, holding, mine->buttons)); });
                bool any = false;
                for (const Sticky& sticky : g_sticky) any = any || sticky.buttons != 0;
                g_anySticky.store(any, std::memory_order_relaxed);
            }
        }
    }
    SetLastError(error);
}

BOOL WINAPI HidPadHold::Result(HANDLE file, LPOVERLAPPED wait, LPDWORD got, BOOL block) {
    const Inside inside;
    const BOOL done = g_result(file, wait, got, block);
    if (g_anyWaiting.load(std::memory_order_acquire) > 0) {
        if (done) Over(file, wait, got != nullptr ? *got : 0);
        else if (GetLastError() != ERROR_IO_INCOMPLETE) Over(file, wait, 0);
    }
    return done;
}

BOOL WINAPI HidPadHold::ResultEx(HANDLE file, LPOVERLAPPED wait, LPDWORD got, DWORD ms, BOOL alertable) {
    const Inside inside;
    const BOOL done = g_resultEx(file, wait, got, ms, alertable);
    if (g_anyWaiting.load(std::memory_order_acquire) > 0) {
        if (done) {
            Over(file, wait, got != nullptr ? *got : 0);
        } else if (const DWORD why = GetLastError(); why != ERROR_IO_INCOMPLETE && why != WAIT_TIMEOUT && why != WAIT_IO_COMPLETION) {
            Over(file, wait, 0);
        }
    }
    return done;
}

HidPadHold::HidPadHold(bool install) {
    if (!install || g_slotCount > 0) return;
    // The functions' own addresses first: a slot can be used as soon as it's swapped.
    const HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
    if (kernel == nullptr) return;
    g_read = reinterpret_cast<ReadFn>(GetProcAddress(kernel, "ReadFile"));
    g_result = reinterpret_cast<ResultFn>(GetProcAddress(kernel, "GetOverlappedResult"));
    g_resultEx = reinterpret_cast<ResultExFn>(GetProcAddress(kernel, "GetOverlappedResultEx"));
    if (g_read == nullptr || g_result == nullptr || g_resultEx == nullptr) return;
    struct Wanted {
        const char* name;
        void* real;
        void* hook;
    };
    const Wanted wanted[] = {
        {"GetOverlappedResult", reinterpret_cast<void*>(g_result), reinterpret_cast<void*>(&Result)},
        {"GetOverlappedResultEx", reinterpret_cast<void*>(g_resultEx), reinterpret_cast<void*>(&ResultEx)},
        {"ReadFile", reinterpret_cast<void*>(g_read), reinterpret_cast<void*>(&Read)},
    };
    for (const HMODULE module : HostModules()) {
        // A program that asks for no HID device reads no controller this way.
        if (FindImportSlots(module, [](const char* name) { return _stricmp(name, "hid.dll") == 0; }, "HidD_GetAttributes").empty()) continue;
        for (const Wanted& one : wanted) {
            for (const ImportSlot& slot : FindImportSlots(module, &IsKernel, one.name)) {
                // Another mod's function in it stays: ViceX would cut it out.
                if (slot.delayed || *slot.at != one.real || g_slotCount >= kMostSlots) continue;
                g_slots[g_slotCount] = {slot.at, *slot.at};
                if (PointSlot(slot.at, one.hook)) ++g_slotCount;
            }
        }
    }
    if (g_slotCount > 0) {
        log::Write("Controller: the host reads PlayStation controllers itself; the menu's buttons stay away from the game while it's open");
    }
}

HidPadHold::~HidPadHold() {
    asked_.store(0, std::memory_order_release);
    if (g_slotCount == 0) return;
    for (int i = 0; i < g_slotCount; ++i) PointSlot(g_slots[i].at, g_slots[i].before);
    g_slotCount = 0;
    g_anySticky.store(false);
    // One of the host's calls may still be in a hook, waiting for a controller
    // that went quiet (half a second in the hosts' code). One that takes longer
    // keeps ViceX's code loaded, unused, instead of coming back to nothing.
    for (int waited = 0; waited < 1000 && g_inside.load(std::memory_order_acquire) > 0; waited += 10) Sleep(10);
    if (g_inside.load(std::memory_order_acquire) > 0) {
        HMODULE self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<const wchar_t*>(&Read), &self);
    }
    Sleep(kLeaveHookMs);
}

void HidPadHold::MenuOpenThisFrame() {
    if (g_slotCount > 0) asked_.store(GetTickCount64(), std::memory_order_release);
}

bool HidPadHold::Installed() const { return g_slotCount > 0; }

}  // namespace vicex::gta6
