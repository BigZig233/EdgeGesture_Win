#include "HidTouchpad.h"

#include "Logger.h"

#include <hidsdi.h>
#include <hidpi.h>
#include <hidusage.h>

#include <algorithm>
#include <cstddef>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace edge {
namespace {

constexpr USAGE kDigitizerPage = 0x0d;
constexpr USAGE kTouchPadUsage = 0x05;
constexpr USAGE kGenericPage = 0x01;
constexpr USAGE kXUsage = 0x30;
constexpr USAGE kYUsage = 0x31;
constexpr USAGE kTipSwitchUsage = 0x42;
constexpr USAGE kContactIdUsage = 0x51;
constexpr USAGE kContactCountUsage = 0x54;
constexpr std::uint64_t kPartialFrameTimeoutMs = 40;

std::string Narrow(const std::wstring& value) {
    if (value.empty()) return {};
    const int count = WideCharToMultiByte(
        CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()),
        nullptr, 0, nullptr, nullptr);
    std::string result(count, '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()),
        result.data(), count, nullptr, nullptr);
    return result;
}

bool ValueCapContains(const HIDP_VALUE_CAPS& cap, USAGE usage) {
    if (cap.IsRange) {
        return usage >= cap.Range.UsageMin && usage <= cap.Range.UsageMax;
    }
    return cap.NotRange.Usage == usage;
}

bool ButtonCapContains(const HIDP_BUTTON_CAPS& cap, USAGE usage) {
    if (cap.IsRange) {
        return usage >= cap.Range.UsageMin && usage <= cap.Range.UsageMax;
    }
    return cap.NotRange.Usage == usage;
}

LONG DecodeLogicalValue(ULONG raw, const HIDP_VALUE_CAPS& cap) {
    if (cap.LogicalMin >= 0 || cap.BitSize == 0 || cap.BitSize >= 32) {
        return static_cast<LONG>(raw);
    }
    const ULONG signBit = 1UL << (cap.BitSize - 1);
    if ((raw & signBit) == 0) return static_cast<LONG>(raw);
    const ULONG mask = (1UL << cap.BitSize) - 1;
    return static_cast<LONG>(raw | ~mask);
}

struct Axis {
    HIDP_VALUE_CAPS cap{};
    USAGE usage = 0;
    bool valid = false;
};

struct ContactCollection {
    USHORT linkCollection = 0;
    Axis x;
    Axis y;
    Axis contactId;
    bool hasTipSwitch = false;
};

}  // namespace

class HidTouchpadDevice {
public:
    bool Initialize(HANDLE handle) {
        handle_ = handle;

        UINT nameLength = 0;
        GetRawInputDeviceInfoW(handle, RIDI_DEVICENAME, nullptr, &nameLength);
        if (nameLength > 0) {
            std::wstring buffer(nameLength, L'\0');
            if (GetRawInputDeviceInfoW(
                    handle, RIDI_DEVICENAME, buffer.data(), &nameLength) != UINT_MAX) {
                if (!buffer.empty() && buffer.back() == L'\0') buffer.pop_back();
                name_ = std::move(buffer);
            }
        }

        UINT size = 0;
        if (GetRawInputDeviceInfoW(
                handle, RIDI_PREPARSEDDATA, nullptr, &size) == UINT_MAX ||
            size == 0) {
            return false;
        }
        preparsed_.resize(size);
        if (GetRawInputDeviceInfoW(
                handle, RIDI_PREPARSEDDATA, preparsed_.data(), &size) == UINT_MAX) {
            return false;
        }

        const auto preparsed = Preparsed();
        if (HidP_GetCaps(preparsed, &caps_) != HIDP_STATUS_SUCCESS) return false;
        if (caps_.UsagePage != kDigitizerPage || caps_.Usage != kTouchPadUsage) {
            return false;
        }

        std::map<USHORT, ContactCollection> collections;
        if (caps_.NumberInputValueCaps > 0) {
            std::vector<HIDP_VALUE_CAPS> caps(caps_.NumberInputValueCaps);
            USHORT count = caps_.NumberInputValueCaps;
            if (HidP_GetValueCaps(HidP_Input, caps.data(), &count, preparsed) !=
                HIDP_STATUS_SUCCESS) {
                return false;
            }
            caps.resize(count);
            for (const auto& cap : caps) {
                if (cap.UsagePage == kDigitizerPage &&
                    ValueCapContains(cap, kContactCountUsage)) {
                    contactCountLinks_.push_back(cap.LinkCollection);
                }
                if (cap.LinkCollection == 0) continue;
                auto& collection = collections[cap.LinkCollection];
                collection.linkCollection = cap.LinkCollection;
                if (cap.UsagePage == kGenericPage && ValueCapContains(cap, kXUsage)) {
                    collection.x = {cap, kXUsage, true};
                }
                if (cap.UsagePage == kGenericPage && ValueCapContains(cap, kYUsage)) {
                    collection.y = {cap, kYUsage, true};
                }
                if (cap.UsagePage == kDigitizerPage &&
                    ValueCapContains(cap, kContactIdUsage)) {
                    collection.contactId = {cap, kContactIdUsage, true};
                }
            }
        }

        if (caps_.NumberInputButtonCaps > 0) {
            std::vector<HIDP_BUTTON_CAPS> caps(caps_.NumberInputButtonCaps);
            USHORT count = caps_.NumberInputButtonCaps;
            if (HidP_GetButtonCaps(HidP_Input, caps.data(), &count, preparsed) !=
                HIDP_STATUS_SUCCESS) {
                return false;
            }
            caps.resize(count);
            for (const auto& cap : caps) {
                if (cap.LinkCollection == 0 ||
                    cap.UsagePage != kDigitizerPage ||
                    !ButtonCapContains(cap, kTipSwitchUsage)) {
                    continue;
                }
                auto& collection = collections[cap.LinkCollection];
                collection.linkCollection = cap.LinkCollection;
                collection.hasTipSwitch = true;
            }
        }

        for (const auto& [link, collection] : collections) {
            if (collection.x.valid && collection.y.valid &&
                collection.contactId.valid && collection.hasTipSwitch) {
                contacts_.push_back(collection);
            }
        }

        std::ostringstream message;
        message << "touchpad opened name=" << Narrow(name_)
                << " inputReportBytes=" << caps_.InputReportByteLength
                << " contactCollections=" << contacts_.size();
        Logger::Instance().Info(message.str());
        return !contacts_.empty();
    }

    void ConsumeReport(
        const BYTE* report,
        ULONG reportLength,
        std::uint64_t nowMs,
        const HidTouchpadManager::FrameCallback& callback) {
        if (assembling_ && nowMs > lastPacketMs_ &&
            nowMs - lastPacketMs_ > kPartialFrameTimeoutMs) {
            Emit(callback, nowMs);
        }

        const auto contactCount = ParseContactCount(report, reportLength);
        const auto contacts = ParseContacts(report, reportLength);

        const bool continuation =
            assembling_ && expectedContacts_ > pending_.size() &&
            contactCount.has_value() && *contactCount == 0;

        if (contactCount.has_value() && *contactCount > 0) {
            if (assembling_ && !pending_.empty()) Emit(callback, nowMs);
            pending_.clear();
            expectedContacts_ = *contactCount;
            assembling_ = true;
        } else if (!continuation) {
            if (assembling_ && !pending_.empty()) Emit(callback, nowMs);
            pending_.clear();
            expectedContacts_ = contactCount.value_or(0);
            assembling_ = true;
        }

        for (const auto& contact : contacts) {
            if (contact.tipDown) pending_.insert_or_assign(contact.id, contact);
        }
        lastPacketMs_ = nowMs;

        if (expectedContacts_ == 0 || pending_.size() >= expectedContacts_) {
            Emit(callback, nowMs);
        }
    }

    void Flush(const HidTouchpadManager::FrameCallback& callback) {
        if (assembling_) Emit(callback, GetTickCount64());
    }

private:
    PHIDP_PREPARSED_DATA Preparsed() {
        return reinterpret_cast<PHIDP_PREPARSED_DATA>(preparsed_.data());
    }

    std::optional<std::uint32_t> ParseContactCount(
        const BYTE* report,
        ULONG reportLength) {
        for (const USHORT link : contactCountLinks_) {
            ULONG value = 0;
            if (HidP_GetUsageValue(
                    HidP_Input,
                    kDigitizerPage,
                    link,
                    kContactCountUsage,
                    &value,
                    Preparsed(),
                    reinterpret_cast<PCHAR>(const_cast<BYTE*>(report)),
                    reportLength) == HIDP_STATUS_SUCCESS) {
                return value;
            }
        }
        ULONG value = 0;
        if (HidP_GetUsageValue(
                HidP_Input,
                kDigitizerPage,
                0,
                kContactCountUsage,
                &value,
                Preparsed(),
                reinterpret_cast<PCHAR>(const_cast<BYTE*>(report)),
                reportLength) == HIDP_STATUS_SUCCESS) {
            return value;
        }
        return std::nullopt;
    }

    std::vector<TouchContact> ParseContacts(
        const BYTE* report,
        ULONG reportLength) {
        std::vector<TouchContact> result;
        for (const auto& collection : contacts_) {
            ULONG xRaw = 0;
            ULONG yRaw = 0;
            ULONG idRaw = 0;
            const auto preparsed = Preparsed();
            auto* reportData = reinterpret_cast<PCHAR>(const_cast<BYTE*>(report));
            if (HidP_GetUsageValue(
                    HidP_Input, kGenericPage, collection.linkCollection,
                    collection.x.usage, &xRaw, preparsed, reportData, reportLength) !=
                HIDP_STATUS_SUCCESS) {
                continue;
            }
            if (HidP_GetUsageValue(
                    HidP_Input, kGenericPage, collection.linkCollection,
                    collection.y.usage, &yRaw, preparsed, reportData, reportLength) !=
                HIDP_STATUS_SUCCESS) {
                continue;
            }
            if (HidP_GetUsageValue(
                    HidP_Input, kDigitizerPage, collection.linkCollection,
                    collection.contactId.usage, &idRaw, preparsed, reportData, reportLength) !=
                HIDP_STATUS_SUCCESS) {
                continue;
            }

            const ULONG maximumUsages = std::max<ULONG>(
                8,
                HidP_MaxUsageListLength(HidP_Input, kDigitizerPage, preparsed));
            std::vector<USAGE> usages(maximumUsages);
            ULONG usageCount = maximumUsages;
            const NTSTATUS usageStatus = HidP_GetUsages(
                HidP_Input,
                kDigitizerPage,
                collection.linkCollection,
                usages.data(),
                &usageCount,
                preparsed,
                reportData,
                reportLength);
            bool tipDown = false;
            if (usageStatus == HIDP_STATUS_SUCCESS) {
                for (ULONG index = 0; index < usageCount; ++index) {
                    if (usages[index] == kTipSwitchUsage) {
                        tipDown = true;
                        break;
                    }
                }
            }

            const LONG x = DecodeLogicalValue(xRaw, collection.x.cap);
            const LONG y = DecodeLogicalValue(yRaw, collection.y.cap);
            const double xRange =
                static_cast<double>(collection.x.cap.LogicalMax) -
                collection.x.cap.LogicalMin;
            const double yRange =
                static_cast<double>(collection.y.cap.LogicalMax) -
                collection.y.cap.LogicalMin;
            if (xRange <= 0.0 || yRange <= 0.0) continue;

            TouchContact contact;
            contact.id = idRaw;
            contact.x = std::clamp(
                (x - collection.x.cap.LogicalMin) / xRange,
                0.0,
                1.0);
            contact.y = std::clamp(
                (y - collection.y.cap.LogicalMin) / yRange,
                0.0,
                1.0);
            contact.tipDown = tipDown;
            result.push_back(contact);
        }
        return result;
    }

    void Emit(
        const HidTouchpadManager::FrameCallback& callback,
        std::uint64_t nowMs) {
        TouchFrame frame;
        frame.deviceId = reinterpret_cast<std::uintptr_t>(handle_);
        frame.timestampMs = nowMs;
        frame.reportedContactCount = expectedContacts_;
        for (const auto& [id, contact] : pending_) {
            frame.contacts.push_back(contact);
        }
        callback(frame);
        pending_.clear();
        expectedContacts_ = 0;
        assembling_ = false;
        lastPacketMs_ = 0;
    }

    HANDLE handle_ = nullptr;
    std::wstring name_;
    std::vector<BYTE> preparsed_;
    HIDP_CAPS caps_{};
    std::vector<ContactCollection> contacts_;
    std::vector<USHORT> contactCountLinks_;

    bool assembling_ = false;
    std::uint32_t expectedContacts_ = 0;
    std::uint64_t lastPacketMs_ = 0;
    std::map<std::uint32_t, TouchContact> pending_;
};

HidTouchpadManager::HidTouchpadManager(FrameCallback callback)
    : callback_(std::move(callback)) {}

HidTouchpadManager::~HidTouchpadManager() {
    Reset();
}

bool HidTouchpadManager::Register(HWND window) {
    RAWINPUTDEVICE device{};
    device.usUsagePage = kDigitizerPage;
    device.usUsage = kTouchPadUsage;
    device.dwFlags = RIDEV_INPUTSINK | RIDEV_DEVNOTIFY;
    device.hwndTarget = window;
    if (!RegisterRawInputDevices(&device, 1, sizeof(device))) {
        Logger::Instance().Error(
            "RegisterRawInputDevices failed: " + std::to_string(GetLastError()));
        return false;
    }
    return true;
}

void HidTouchpadManager::EnumerateDevices() {
    UINT count = 0;
    if (GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST)) == UINT_MAX) {
        return;
    }
    std::vector<RAWINPUTDEVICELIST> devices(count);
    if (GetRawInputDeviceList(devices.data(), &count, sizeof(RAWINPUTDEVICELIST)) == UINT_MAX) {
        return;
    }
    std::size_t touchpads = 0;
    for (const auto& entry : devices) {
        if (entry.dwType != RIM_TYPEHID) continue;
        RID_DEVICE_INFO info{};
        info.cbSize = sizeof(info);
        UINT infoSize = sizeof(info);
        if (GetRawInputDeviceInfoW(
                entry.hDevice, RIDI_DEVICEINFO, &info, &infoSize) == UINT_MAX) {
            continue;
        }
        if (info.hid.usUsagePage == kDigitizerPage &&
            info.hid.usUsage == kTouchPadUsage) {
            ++touchpads;
        }
    }
    Logger::Instance().Info(
        "precision touchpads visible to Raw Input: " + std::to_string(touchpads));
}

void HidTouchpadManager::HandleInput(HRAWINPUT input) {
    UINT size = 0;
    if (GetRawInputData(
            input, RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER)) == UINT_MAX ||
        size == 0) {
        return;
    }
    std::vector<BYTE> buffer(size);
    if (GetRawInputData(
            input, RID_INPUT, buffer.data(), &size, sizeof(RAWINPUTHEADER)) != size) {
        return;
    }

    auto* raw = reinterpret_cast<RAWINPUT*>(buffer.data());
    if (raw->header.dwType != RIM_TYPEHID ||
        raw->data.hid.dwSizeHid == 0 ||
        raw->data.hid.dwCount == 0) {
        return;
    }
    HidTouchpadDevice* device = GetOrCreate(raw->header.hDevice);
    if (!device) return;

    const std::size_t dataOffset =
        offsetof(RAWINPUT, data) + offsetof(RAWHID, bRawData);
    const std::size_t byteCount =
        static_cast<std::size_t>(raw->data.hid.dwSizeHid) *
        raw->data.hid.dwCount;
    if (dataOffset + byteCount > buffer.size()) {
        Logger::Instance().Error("Raw HID packet length exceeds WM_INPUT buffer");
        return;
    }

    const BYTE* reports = raw->data.hid.bRawData;
    for (DWORD index = 0; index < raw->data.hid.dwCount; ++index) {
        device->ConsumeReport(
            reports + index * raw->data.hid.dwSizeHid,
            raw->data.hid.dwSizeHid,
            GetTickCount64(),
            callback_);
    }
}

void HidTouchpadManager::HandleDeviceChange(WPARAM change, HANDLE device) {
    if (change == GIDC_REMOVAL) {
        const auto it = devices_.find(device);
        if (it != devices_.end()) {
            it->second->Flush(callback_);
            devices_.erase(it);
        }
        TouchFrame frame;
        frame.deviceId = reinterpret_cast<std::uintptr_t>(device);
        frame.timestampMs = GetTickCount64();
        callback_(frame);
        Logger::Instance().Info("touchpad removed");
    } else if (change == GIDC_ARRIVAL) {
        devices_.erase(device);
        Logger::Instance().Info("touchpad arrived");
    }
}

void HidTouchpadManager::Reset() {
    devices_.clear();
}

HidTouchpadDevice* HidTouchpadManager::GetOrCreate(HANDLE device) {
    const auto existing = devices_.find(device);
    if (existing != devices_.end()) return existing->second.get();

    auto touchpad = std::make_unique<HidTouchpadDevice>();
    if (!touchpad->Initialize(device)) {
        Logger::Instance().Error("failed to parse precision touchpad HID capabilities");
        return nullptr;
    }
    HidTouchpadDevice* result = touchpad.get();
    devices_.emplace(device, std::move(touchpad));
    return result;
}

}  // namespace edge
