// The controllers ViceX's menu and options listen to: Xbox ones (and whatever
// passes for one, as Steam Input and DS4Windows make others do) through XInput,
// and PlayStation 4 and 5 ones, which XInput doesn't list, straight from the
// device (SonyPad.h). All of them count as one: what any holds is held.
//
// Everything here runs on ViceX's own thread, never the game's, and nothing
// waits: a report that hasn't come is read next time. A PlayStation controller
// is looked for when ViceX starts and when Windows says a device came, not by
// asking again and again; one that isn't there costs nothing. It's opened to
// read only and shared, so the game and other programs go on using it.
#pragma once

#include <windows.h>
#include <xinput.h>

#include <memory>

namespace vicex::gta6 {

class Pads {
public:
    Pads();
    ~Pads();
    Pads(const Pads&) = delete;
    Pads& operator=(const Pads&) = delete;

    // Once a frame with the game in front, before Now.
    void Poll();
    // The game isn't in front: nothing is held.
    void Rest() { now_ = {}; any_ = false; }

    // What the last Poll saw, all controllers together; false with none connected.
    bool Now(XINPUT_GAMEPAD& pad) const {
        pad = now_;
        return any_;
    }

    // `more` on top of `all`: every button, the deeper trigger, the stick pushed further.
    static void Merge(XINPUT_GAMEPAD& all, const XINPUT_GAMEPAD& more);

private:
    struct Sony;  // the PlayStation ones

    void PollXbox();

    using GetState = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
    HMODULE library_ = nullptr;
    GetState getState_ = nullptr;
    bool connected_[XUSER_MAX_COUNT] = {};
    // Asking for a controller that isn't there is slow: one place at a time, now and then.
    DWORD nextPlace_ = 0;
    ULONGLONG nextLook_ = 0;

    std::unique_ptr<Sony> sony_;
    XINPUT_GAMEPAD now_{};
    bool any_ = false;
};

}  // namespace vicex::gta6
