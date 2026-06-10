#include "Actions.h"

#include "InputMarker.h"
#include "Logger.h"

#include <Wbemidl.h>
#include <combaseapi.h>
#include <oleauto.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>

namespace edge {
namespace {

class ScopedBstr {
public:
    explicit ScopedBstr(const wchar_t* value) : value_(SysAllocString(value)) {}
    ~ScopedBstr() { SysFreeString(value_); }
    operator BSTR() const { return value_; }
private:
    BSTR value_ = nullptr;
};

std::string HResultText(HRESULT result) {
    std::ostringstream output;
    output << "0x" << std::hex << std::uppercase
           << static_cast<unsigned long>(result);
    return output.str();
}

bool SendSystemKey(WORD key, unsigned int repeatCount = 1) {
    for (unsigned int index = 0; index < repeatCount; ++index) {
        INPUT inputs[2]{};
        inputs[0].type = INPUT_KEYBOARD;
        inputs[0].ki.wVk = key;
        inputs[0].ki.dwFlags = KEYEVENTF_EXTENDEDKEY;
        inputs[0].ki.dwExtraInfo = kInjectedInputMarker;
        inputs[1] = inputs[0];
        inputs[1].ki.dwFlags = KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP;
        if (SendInput(2, inputs, sizeof(INPUT)) != 2) return false;
    }
    return true;
}

HRESULT ConnectWmi(IWbemServices** services) {
    *services = nullptr;
    IWbemLocator* locator = nullptr;
    HRESULT result = CoCreateInstance(
        CLSID_WbemLocator,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&locator));
    if (FAILED(result)) return result;

    ScopedBstr namespacePath(L"ROOT\\WMI");
    result = locator->ConnectServer(
        namespacePath,
        nullptr,
        nullptr,
        nullptr,
        0,
        nullptr,
        nullptr,
        services);
    locator->Release();
    if (FAILED(result)) return result;

    result = CoSetProxyBlanket(
        *services,
        RPC_C_AUTHN_WINNT,
        RPC_C_AUTHZ_NONE,
        nullptr,
        RPC_C_AUTHN_LEVEL_CALL,
        RPC_C_IMP_LEVEL_IMPERSONATE,
        nullptr,
        EOAC_NONE);
    if (FAILED(result)) {
        (*services)->Release();
        *services = nullptr;
    }
    return result;
}

bool ReadBrightnessValue(int& brightness) {
    IWbemServices* services = nullptr;
    if (FAILED(ConnectWmi(&services))) return false;

    ScopedBstr queryLanguage(L"WQL");
    ScopedBstr query(L"SELECT CurrentBrightness FROM WmiMonitorBrightness WHERE Active=TRUE");
    IEnumWbemClassObject* enumerator = nullptr;
    HRESULT result = services->ExecQuery(
        queryLanguage,
        query,
        WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
        nullptr,
        &enumerator);
    services->Release();
    if (FAILED(result) || !enumerator) return false;

    IWbemClassObject* object = nullptr;
    ULONG returned = 0;
    result = enumerator->Next(WBEM_INFINITE, 1, &object, &returned);
    enumerator->Release();
    if (FAILED(result) || returned == 0 || !object) return false;

    VARIANT value;
    VariantInit(&value);
    result = object->Get(L"CurrentBrightness", 0, &value, nullptr, nullptr);
    object->Release();
    if (FAILED(result)) {
        VariantClear(&value);
        return false;
    }
    if (value.vt == VT_UI1) brightness = value.bVal;
    else if (value.vt == VT_I4) brightness = value.lVal;
    else {
        VariantClear(&value);
        return false;
    }
    VariantClear(&value);
    return true;
}

bool WriteBrightnessValue(int brightness) {
    IWbemServices* services = nullptr;
    HRESULT result = ConnectWmi(&services);
    if (FAILED(result)) {
        Logger::Instance().Error(
            "Brightness WMI connection failed: " + HResultText(result));
        return false;
    }

    ScopedBstr queryLanguage(L"WQL");
    ScopedBstr query(L"SELECT * FROM WmiMonitorBrightnessMethods WHERE Active=TRUE");
    IEnumWbemClassObject* enumerator = nullptr;
    result = services->ExecQuery(
        queryLanguage,
        query,
        WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
        nullptr,
        &enumerator);
    if (FAILED(result) || !enumerator) {
        services->Release();
        return false;
    }

    IWbemClassObject* target = nullptr;
    ULONG returned = 0;
    result = enumerator->Next(WBEM_INFINITE, 1, &target, &returned);
    enumerator->Release();
    if (FAILED(result) || returned == 0 || !target) {
        services->Release();
        return false;
    }

    VARIANT objectPath;
    VariantInit(&objectPath);
    result = target->Get(L"__PATH", 0, &objectPath, nullptr, nullptr);
    target->Release();
    if (FAILED(result) || objectPath.vt != VT_BSTR) {
        VariantClear(&objectPath);
        services->Release();
        return false;
    }

    IWbemClassObject* classObject = nullptr;
    ScopedBstr className(L"WmiMonitorBrightnessMethods");
    result = services->GetObject(className, 0, nullptr, &classObject, nullptr);
    if (FAILED(result) || !classObject) {
        VariantClear(&objectPath);
        services->Release();
        return false;
    }

    IWbemClassObject* inputDefinition = nullptr;
    result = classObject->GetMethod(
        L"WmiSetBrightness",
        0,
        &inputDefinition,
        nullptr);
    classObject->Release();
    if (FAILED(result) || !inputDefinition) {
        VariantClear(&objectPath);
        services->Release();
        return false;
    }

    IWbemClassObject* input = nullptr;
    result = inputDefinition->SpawnInstance(0, &input);
    inputDefinition->Release();
    if (FAILED(result) || !input) {
        VariantClear(&objectPath);
        services->Release();
        return false;
    }

    VARIANT timeout;
    VariantInit(&timeout);
    timeout.vt = VT_I4;
    timeout.lVal = 0;
    result = input->Put(L"Timeout", 0, &timeout, 0);
    VariantClear(&timeout);
    if (FAILED(result)) {
        Logger::Instance().Error(
            "Brightness Timeout parameter failed: " + HResultText(result));
        input->Release();
        VariantClear(&objectPath);
        services->Release();
        return false;
    }

    VARIANT level;
    VariantInit(&level);
    level.vt = VT_UI1;
    level.bVal = static_cast<BYTE>(std::clamp(brightness, 0, 100));
    result = input->Put(L"Brightness", 0, &level, 0);
    VariantClear(&level);
    if (FAILED(result)) {
        Logger::Instance().Error(
            "Brightness value parameter failed: " + HResultText(result));
        input->Release();
        VariantClear(&objectPath);
        services->Release();
        return false;
    }

    ScopedBstr methodName(L"WmiSetBrightness");
    IWbemClassObject* output = nullptr;
    result = services->ExecMethod(
        objectPath.bstrVal,
        methodName,
        0,
        nullptr,
        input,
        &output,
        nullptr);
    input->Release();
    VariantClear(&objectPath);
    services->Release();
    if (FAILED(result)) {
        Logger::Instance().Error(
            "WmiSetBrightness ExecMethod failed: " + HResultText(result));
        if (output) output->Release();
        return false;
    }

    bool succeeded = true;
    if (output) {
        VARIANT returnValue;
        VariantInit(&returnValue);
        if (SUCCEEDED(output->Get(
                L"ReturnValue",
                0,
                &returnValue,
                nullptr,
                nullptr))) {
            if (returnValue.vt == VT_UI4) succeeded = returnValue.ulVal == 0;
            else if (returnValue.vt == VT_I4) succeeded = returnValue.lVal == 0;
        }
        VariantClear(&returnValue);
        output->Release();
    }
    if (!succeeded) {
        Logger::Instance().Error("WmiSetBrightness returned a non-zero status");
    }
    return succeeded;
}

}  // namespace

bool RunBrightnessTest(int brightness) {
    const HRESULT initializeResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool uninitialize = SUCCEEDED(initializeResult);
    if (FAILED(initializeResult) && initializeResult != RPC_E_CHANGED_MODE) {
        Logger::Instance().Error(
            "Brightness test COM initialization failed: " +
            HResultText(initializeResult));
        return false;
    }

    int before = -1;
    const bool readBefore = ReadBrightnessValue(before);
    const bool written = WriteBrightnessValue(brightness);
    Sleep(200);
    int after = -1;
    const bool readAfter = ReadBrightnessValue(after);

    std::ostringstream message;
    message << "brightness test before=" << (readBefore ? before : -1)
            << " target=" << brightness
            << " after=" << (readAfter ? after : -1)
            << " write=" << (written ? "success" : "failed");
    Logger::Instance().Info(message.str());

    if (uninitialize) CoUninitialize();
    return written && readAfter && after == std::clamp(brightness, 0, 100);
}

class BrightnessWorker {
public:
    BrightnessWorker(std::uint32_t throttleMs, double stepPercent)
        : stepPercent_(stepPercent),
          throttleMs_(throttleMs),
          thread_(&BrightnessWorker::Run, this) {}

    ~BrightnessWorker() {
        {
            std::lock_guard lock(mutex_);
            stop_ = true;
        }
        condition_.notify_all();
        if (thread_.joinable()) thread_.join();
    }

    void SetThrottle(std::uint32_t value) {
        std::lock_guard lock(mutex_);
        throttleMs_ = value;
    }

    void SetStepPercent(double value) {
        std::lock_guard lock(mutex_);
        stepPercent_ = value;
        pendingDelta_ = 0.0;
    }

    void Begin() {
        {
            std::lock_guard lock(mutex_);
            beginRequested_ = true;
            endRequested_ = false;
            pendingDelta_ = 0.0;
        }
        condition_.notify_all();
    }

    void Adjust(double amount) {
        {
            std::lock_guard lock(mutex_);
            pendingDelta_ += amount;
        }
        condition_.notify_all();
    }

    void End() {
        {
            std::lock_guard lock(mutex_);
            endRequested_ = true;
        }
        condition_.notify_all();
    }

private:
    void Run() {
        const HRESULT comResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool comInitialized = SUCCEEDED(comResult);
        auto nextWrite = std::chrono::steady_clock::now();

        std::unique_lock lock(mutex_);
        while (!stop_) {
            condition_.wait(lock, [this] {
                return stop_ || beginRequested_ || endRequested_ ||
                       std::abs(pendingDelta_) >= stepPercent_;
            });
            if (stop_) break;

            if (beginRequested_) {
                beginRequested_ = false;
                active_ = false;
                lock.unlock();
                int current = 0;
                const bool available = ReadBrightnessValue(current);
                lock.lock();
                if (available) {
                    currentBrightness_ = current;
                    active_ = true;
                } else {
                    pendingDelta_ = 0.0;
                    Logger::Instance().Error(
                        "No active WMI monitor brightness interface was found");
                }
                nextWrite = std::chrono::steady_clock::now();
            }

            if (active_ && std::abs(pendingDelta_) >= stepPercent_) {
                const auto now = std::chrono::steady_clock::now();
                if (now < nextWrite) {
                    condition_.wait_until(lock, nextWrite, [this] {
                        return stop_ || beginRequested_;
                    });
                    continue;
                }
                const int requestedSteps =
                    static_cast<int>(pendingDelta_ / stepPercent_);
                const int steps = std::clamp(requestedSteps, -8, 8);
                const double consumedDelta = steps * stepPercent_;
                pendingDelta_ -= consumedDelta;
                const int target = std::clamp(
                    static_cast<int>(
                        std::lround(currentBrightness_ + consumedDelta)),
                    0,
                    100);
                const std::uint32_t throttle = throttleMs_;
                if (target == currentBrightness_) {
                    pendingDelta_ = 0.0;
                    continue;
                }
                lock.unlock();
                const bool written = WriteBrightnessValue(target);
                lock.lock();
                if (written) currentBrightness_ = target;
                else {
                    pendingDelta_ = 0.0;
                    active_ = false;
                }
                nextWrite = std::chrono::steady_clock::now() +
                    std::chrono::milliseconds(throttle);
            }

            if (endRequested_ && std::abs(pendingDelta_) < stepPercent_) {
                endRequested_ = false;
                active_ = false;
                pendingDelta_ = 0.0;
            }
        }
        lock.unlock();
        if (comInitialized) CoUninitialize();
    }

    std::mutex mutex_;
    std::condition_variable condition_;
    bool stop_ = false;
    bool beginRequested_ = false;
    bool endRequested_ = false;
    bool active_ = false;
    double pendingDelta_ = 0.0;
    int currentBrightness_ = 0;
    double stepPercent_ = 2.0;
    std::uint32_t throttleMs_ = 50;
    std::thread thread_;
};

ActionDispatcher::ActionDispatcher(
    MouseSuppressor& suppressor,
    const Config& config)
    : suppressor_(suppressor),
      config_(config),
      brightness_(std::make_unique<BrightnessWorker>(
          config.edge.brightnessThrottleMs,
          config.edge.brightnessStepPercent)) {}

ActionDispatcher::~ActionDispatcher() {
    EmergencyRelease();
    brightness_.reset();
}

void ActionDispatcher::SetConfig(const Config& config) {
    config_ = config;
    brightness_->SetThrottle(config.edge.brightnessThrottleMs);
    brightness_->SetStepPercent(config.edge.brightnessStepPercent);
}

void ActionDispatcher::BeginSuppression() {
    suppressor_.BeginCandidate();
}

void ActionDispatcher::ConfirmSuppression() {
    suppressor_.Confirm();
}

void ActionDispatcher::CancelSuppression() {
    suppressor_.CancelAndReplay();
}

void ActionDispatcher::DiscardSuppression() {
    suppressor_.Discard();
}

void ActionDispatcher::EndSuppression() {
    suppressor_.End();
}

void ActionDispatcher::BeginEdgeAction(ActionType action) {
    if (action == ActionType::Brightness) brightness_->Begin();
    else if (action == ActionType::Volume) volumeKeyAccumulator_ = 0.0;
}

void ActionDispatcher::AdjustEdgeAction(ActionType action, double amount) {
    if (action == ActionType::Brightness) brightness_->Adjust(amount);
    else if (action == ActionType::Volume) AdjustVolume(amount);
}

void ActionDispatcher::EndEdgeAction(ActionType action) {
    if (action == ActionType::Brightness) brightness_->End();
    else if (action == ActionType::Volume) volumeKeyAccumulator_ = 0.0;
}

void ActionDispatcher::TriggerAction(ActionType action) {
    if (action == ActionType::CtrlF12) {
        SendShortcut(VK_F12);
    } else if (action == ActionType::EdgeCtrlW) {
        if (ForegroundProcessIsEdge()) SendShortcut('W');
        else Logger::Instance().Diagnostic("right corner ignored: foreground is not msedge.exe");
    }
}

void ActionDispatcher::BeginDrag() {
    DWORD downFlag = MOUSEEVENTF_LEFTDOWN;
    switch (config_.threeFingerDrag.button) {
        case MouseButton::Left:
            downFlag = MOUSEEVENTF_LEFTDOWN;
            break;
        case MouseButton::Right:
            downFlag = MOUSEEVENTF_RIGHTDOWN;
            break;
        case MouseButton::Middle:
            downFlag = MOUSEEVENTF_MIDDLEDOWN;
            break;
    }
    if (!dragButtonDown_ && SendMouse(downFlag)) {
        dragButtonDown_ = true;
    }
}

void ActionDispatcher::MoveDrag(double normalizedDx, double normalizedDy) {
    const int width = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const int height = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    const double pixelX = normalizedDx * std::max(width, 1) + mouseRemainderX_;
    const double pixelY = normalizedDy * std::max(height, 1) + mouseRemainderY_;
    const LONG dx = static_cast<LONG>(pixelX);
    const LONG dy = static_cast<LONG>(pixelY);
    mouseRemainderX_ = pixelX - dx;
    mouseRemainderY_ = pixelY - dy;
    if (dx != 0 || dy != 0) SendMouse(MOUSEEVENTF_MOVE, dx, dy);
}

void ActionDispatcher::EndDrag() {
    if (dragButtonDown_) {
        DWORD upFlag = MOUSEEVENTF_LEFTUP;
        switch (config_.threeFingerDrag.button) {
            case MouseButton::Left:
                upFlag = MOUSEEVENTF_LEFTUP;
                break;
            case MouseButton::Right:
                upFlag = MOUSEEVENTF_RIGHTUP;
                break;
            case MouseButton::Middle:
                upFlag = MOUSEEVENTF_MIDDLEUP;
                break;
        }
        SendMouse(upFlag);
        dragButtonDown_ = false;
    }
    mouseRemainderX_ = 0.0;
    mouseRemainderY_ = 0.0;
}

void ActionDispatcher::EmergencyRelease() {
    EndDrag();
    brightness_->End();
    suppressor_.ForceEnd();
    ClipCursor(nullptr);
}

void ActionDispatcher::AdjustVolume(double amount) {
    constexpr double keyStep = 0.02;
    constexpr int maximumRepeats = 8;

    volumeKeyAccumulator_ += amount;
    const int requestedRepeats = static_cast<int>(
        std::abs(volumeKeyAccumulator_) / keyStep);
    const int repeats = std::min(requestedRepeats, maximumRepeats);
    if (repeats == 0) return;

    const bool increasing = volumeKeyAccumulator_ > 0.0;
    const WORD key = increasing ? VK_VOLUME_UP : VK_VOLUME_DOWN;
    if (!SendSystemKey(key, static_cast<unsigned int>(repeats))) {
        Logger::Instance().Error("Windows volume key injection failed");
        volumeKeyAccumulator_ = 0.0;
        return;
    }
    volumeKeyAccumulator_ +=
        (increasing ? -1.0 : 1.0) * repeats * keyStep;
}

void ActionDispatcher::SendShortcut(WORD key) {
    INPUT inputs[4]{};
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = VK_CONTROL;
    inputs[0].ki.dwExtraInfo = kInjectedInputMarker;
    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = key;
    inputs[1].ki.dwExtraInfo = kInjectedInputMarker;
    inputs[2] = inputs[1];
    inputs[2].ki.dwFlags = KEYEVENTF_KEYUP;
    inputs[3] = inputs[0];
    inputs[3].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(4, inputs, sizeof(INPUT));
}

bool ActionDispatcher::ForegroundProcessIsEdge() {
    const HWND foreground = GetForegroundWindow();
    if (!foreground) return false;

    DWORD processId = 0;
    GetWindowThreadProcessId(foreground, &processId);
    if (!processId) return false;

    HANDLE process = OpenProcess(
        PROCESS_QUERY_LIMITED_INFORMATION,
        FALSE,
        processId);
    if (!process) return false;

    std::wstring path(32768, L'\0');
    DWORD size = static_cast<DWORD>(path.size());
    const bool success = QueryFullProcessImageNameW(
        process,
        0,
        path.data(),
        &size) != FALSE;
    CloseHandle(process);
    if (!success) return false;
    path.resize(size);
    return _wcsicmp(std::filesystem::path(path).filename().c_str(), L"msedge.exe") == 0;
}

bool ActionDispatcher::SendMouse(DWORD flags, LONG dx, LONG dy) {
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dx = dx;
    input.mi.dy = dy;
    input.mi.dwFlags = flags;
    input.mi.dwExtraInfo = kInjectedInputMarker;
    return SendInput(1, &input, sizeof(INPUT)) == 1;
}

bool RunVolumeFlyoutTest() {
    const bool muted = SendSystemKey(VK_VOLUME_MUTE);
    Sleep(150);
    const bool restored = SendSystemKey(VK_VOLUME_MUTE);
    Sleep(500);
    Logger::Instance().Info(
        muted && restored
            ? "Windows volume flyout test completed"
            : "Windows volume flyout test failed");
    return muted && restored;
}

}  // namespace edge
