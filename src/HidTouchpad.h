#pragma once

#include "TouchTypes.h"

#include <Windows.h>

#include <functional>
#include <memory>
#include <unordered_map>

namespace edge {

class HidTouchpadDevice;

class HidTouchpadManager {
public:
    using FrameCallback = std::function<void(const TouchFrame&)>;

    explicit HidTouchpadManager(FrameCallback callback);
    ~HidTouchpadManager();

    bool Register(HWND window);
    void EnumerateDevices();
    void HandleInput(HRAWINPUT input);
    void HandleDeviceChange(WPARAM change, HANDLE device);
    void Reset();

private:
    HidTouchpadDevice* GetOrCreate(HANDLE device);

    FrameCallback callback_;
    std::unordered_map<HANDLE, std::unique_ptr<HidTouchpadDevice>> devices_;
};

}  // namespace edge
