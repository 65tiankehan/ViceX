#include "gta6/Pads.h"

#include "gta6/Log.h"
#include "gta6/SonyPad.h"

#include <initguid.h>

#include <cfgmgr32.h>
#include <hidclass.h>
#include <hidsdi.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <string>
#include <vector>

namespace vicex::gta6 {

namespace {

constexpr ULONGLONG kLookEveryMs = 500;
// A controller sends full reports all the time: this long without one, it's
// off or out of reach (Windows can keep a Bluetooth one listed), and nothing
// on it is held. The short Bluetooth reports may come only on a change.
constexpr ULONGLONG kSilentMs = 500;
constexpr ULONGLONG kSilentShortMs = 3000;
// Reports read in one go: Windows keeps 32 waiting.
constexpr int kMostReports = 64;

// Sony's vendor in a device's path, "vid_054c" by cable and "vid&0002054c" by
// Bluetooth, so no other device is even opened.
bool NamesSony(const wchar_t* path) {
    std::wstring lower(path);
    for (wchar_t& c : lower) c = static_cast<wchar_t>(std::towlower(c));
    return lower.find(L"054c") != std::wstring::npos;
}

int Far(SHORT x, SHORT y) { return static_cast<int>(x) * x / 2 + static_cast<int>(y) * y / 2; }

}  // namespace

void Pads::Merge(XINPUT_GAMEPAD& all, const XINPUT_GAMEPAD& more) {
    all.wButtons |= more.wButtons;
    all.bLeftTrigger = std::max(all.bLeftTrigger, more.bLeftTrigger);
    all.bRightTrigger = std::max(all.bRightTrigger, more.bRightTrigger);
    if (Far(more.sThumbLX, more.sThumbLY) > Far(all.sThumbLX, all.sThumbLY)) {
        all.sThumbLX = more.sThumbLX;
        all.sThumbLY = more.sThumbLY;
    }
    if (Far(more.sThumbRX, more.sThumbRY) > Far(all.sThumbRX, all.sThumbRY)) {
        all.sThumbRX = more.sThumbRX;
        all.sThumbRY = more.sThumbRY;
    }
}

struct Pads::Sony {
    // One open controller, with one read of it always waiting.
    struct Device {
        std::wstring path;
        HANDLE file = INVALID_HANDLE_VALUE;
        OVERLAPPED wait{};
        std::vector<BYTE> report;
        sony::Kind kind = sony::Kind::None;
        bool bluetooth = false;
        bool adapter = false;
        bool waiting = false;
        bool full = true;
        ULONGLONG heard = 0;
        XINPUT_GAMEPAD held{};

        Device() = default;
        Device(const Device&) = delete;
        Device& operator=(const Device&) = delete;
        ~Device() {
            if (waiting) {
                // Windows writes into `report` until the read is over.
                DWORD got = 0;
                CancelIoEx(file, &wait);
                GetOverlappedResult(file, &wait, &got, TRUE);
            }
            if (wait.hEvent != nullptr) CloseHandle(wait.hEvent);
            if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
        }

        // False: the controller is gone.
        bool Read(ULONGLONG now) {
            for (int i = 0; i < kMostReports; ++i) {
                DWORD got = 0;
                if (!waiting) {
                    if (!ReadFile(file, report.data(), static_cast<DWORD>(report.size()), nullptr, &wait) && GetLastError() != ERROR_IO_PENDING) {
                        return false;
                    }
                    waiting = true;
                }
                if (!GetOverlappedResult(file, &wait, &got, FALSE)) {
                    if (GetLastError() == ERROR_IO_INCOMPLETE) break;
                    waiting = false;
                    return false;
                }
                waiting = false;
                if (sony::Read(kind, bluetooth, adapter, report.data(), got, held, &full)) heard = now;
            }
            if (now - heard > (full ? kSilentMs : kSilentShortMs)) held = {};
            return true;
        }
    };

    std::vector<std::unique_ptr<Device>> devices;
    std::atomic<bool> look{true};
    HCMNOTIFICATION notice = nullptr;

    Sony() {
        CM_NOTIFY_FILTER filter{};
        filter.cbSize = sizeof(filter);
        filter.FilterType = CM_NOTIFY_FILTER_TYPE_DEVICEINTERFACE;
        filter.u.DeviceInterface.ClassGuid = GUID_DEVINTERFACE_HID;
        if (CM_Register_Notification(&filter, this, &Came, &notice) != CR_SUCCESS) {
            notice = nullptr;
            log::Write("Controllers: Windows won't say when one is connected; a PlayStation one has to be on when the game starts");
        }
    }
    ~Sony() {
        // Waits for a notice being given, so none comes into an unloaded ViceX.
        if (notice != nullptr) CM_Unregister_Notification(notice);
    }

    static DWORD CALLBACK Came(HCMNOTIFICATION, PVOID context, CM_NOTIFY_ACTION action, PCM_NOTIFY_EVENT_DATA event, DWORD) {
        if (action == CM_NOTIFY_ACTION_DEVICEINTERFACEARRIVAL && event != nullptr && NamesSony(event->u.DeviceInterface.SymbolicLink)) {
            static_cast<Sony*>(context)->look.store(true, std::memory_order_release);
        }
        return ERROR_SUCCESS;
    }

    void Look() {
        GUID hid = GUID_DEVINTERFACE_HID;
        std::vector<wchar_t> list;
        for (int tries = 0; tries < 3; ++tries) {
            ULONG size = 0;
            if (CM_Get_Device_Interface_List_SizeW(&size, &hid, nullptr, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS || size == 0) return;
            list.assign(size, L'\0');
            const CONFIGRET result = CM_Get_Device_Interface_ListW(&hid, nullptr, list.data(), size, CM_GET_DEVICE_INTERFACE_LIST_PRESENT);
            if (result == CR_SUCCESS) break;
            list.clear();
            if (result != CR_BUFFER_SMALL) return;  // it grew in between
        }
        if (list.empty()) return;
        for (const wchar_t* path = list.data(); *path != L'\0'; path += std::wcslen(path) + 1) {
            if (NamesSony(path)) Open(path);
        }
    }

    void Open(const wchar_t* path) {
        for (const auto& device : devices) {
            if (_wcsicmp(device->path.c_str(), path) == 0) return;
        }
        auto device = std::make_unique<Device>();
        device->path = path;
        device->file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        // Another program may keep it to itself (DS4Windows can): that one makes it an Xbox controller.
        if (device->file == INVALID_HANDLE_VALUE) return;
        HIDD_ATTRIBUTES is{};
        is.Size = sizeof(is);
        if (!HidD_GetAttributes(device->file, &is)) return;
        device->kind = sony::KindOf(is.VendorID, is.ProductID);
        if (device->kind == sony::Kind::None) return;
        PHIDP_PREPARSED_DATA data = nullptr;
        if (!HidD_GetPreparsedData(device->file, &data)) return;
        HIDP_CAPS caps{};
        const bool known = HidP_GetCaps(data, &caps) == HIDP_STATUS_SUCCESS;
        HidD_FreePreparsedData(data);
        constexpr USAGE kGenericDesktop = 0x01, kGamepad = 0x05;
        if (!known || caps.UsagePage != kGenericDesktop || caps.Usage != kGamepad || !sony::IsReportSize(caps.InputReportByteLength)) return;
        device->report.resize(caps.InputReportByteLength);
        device->bluetooth = caps.InputReportByteLength != sony::kUsbReport;
        device->adapter = is.ProductID == sony::kWirelessAdapter;
        device->heard = GetTickCount64();
        device->wait.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (device->wait.hEvent == nullptr) return;
        log::Write(std::string("Controllers: ") + (device->kind == sony::Kind::DualSense ? "a PS5 one" : "a PS4 one") +
                   (device->adapter ? " (wireless adapter)" : device->bluetooth ? " (Bluetooth)" : " (cable)") + " works the menu");
        devices.push_back(std::move(device));
    }

    bool Poll(XINPUT_GAMEPAD& all) {
        if (look.exchange(false, std::memory_order_acq_rel)) Look();
        const ULONGLONG now = GetTickCount64();
        for (auto it = devices.begin(); it != devices.end();) {
            if (!(*it)->Read(now)) {
                log::Write("Controllers: the PlayStation one went away");
                it = devices.erase(it);
                continue;
            }
            Merge(all, (*it)->held);
            ++it;
        }
        return !devices.empty();
    }
};

Pads::Pads() : sony_(std::make_unique<Sony>()) {
    // Loaded here, not imported, so a PC without it still runs ViceX.
    library_ = LoadLibraryW(L"xinput1_4.dll");
    if (library_ != nullptr) getState_ = reinterpret_cast<GetState>(GetProcAddress(library_, "XInputGetState"));
}

Pads::~Pads() {
    if (library_ != nullptr) FreeLibrary(library_);
}

void Pads::PollXbox() {
    if (getState_ == nullptr) return;
    const auto read = [this](DWORD place) {
        XINPUT_STATE state{};
        connected_[place] = getState_(place, &state) == ERROR_SUCCESS;
        if (!connected_[place]) return;
        any_ = true;
        Merge(now_, state.Gamepad);
    };
    for (DWORD place = 0; place < XUSER_MAX_COUNT; ++place) {
        if (connected_[place]) read(place);
    }
    const ULONGLONG now = GetTickCount64();
    if (now < nextLook_) return;
    nextLook_ = now + kLookEveryMs;
    for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i) {
        const DWORD place = (nextPlace_ + i) % XUSER_MAX_COUNT;
        if (connected_[place]) continue;
        read(place);
        nextPlace_ = place + 1;
        return;
    }
}

void Pads::Poll() {
    now_ = {};
    any_ = false;
    PollXbox();
    if (sony_->Poll(now_)) any_ = true;
}

}  // namespace vicex::gta6
