#include "App.h"

#include "Logger.h"

#include <Dbt.h>
#include <objbase.h>
#include <powrprof.h>

#include <cstdlib>
#include <fstream>
#include <sstream>

namespace edge {
namespace {

constexpr wchar_t kWindowClass[] = L"EdgeGestureCore.MessageWindow";
constexpr UINT_PTR kTimerId = 1;
constexpr UINT kTimerIntervalMs = 20;

std::filesystem::path LocalDataDirectory() {
    wchar_t buffer[32768]{};
    const DWORD length = GetEnvironmentVariableW(
        L"LOCALAPPDATA",
        buffer,
        static_cast<DWORD>(std::size(buffer)));
    if (length > 0 && length < std::size(buffer)) {
        return std::filesystem::path(buffer) / L"EdgeGestureCore";
    }
    return std::filesystem::temp_directory_path() / L"EdgeGestureCore";
}

}  // namespace

Application* Application::instance_ = nullptr;

Application::Application(
    std::filesystem::path configPath,
    bool forceDiagnostic,
    std::uint32_t exitAfterMs)
    : configPath_(std::move(configPath)),
      forceDiagnostic_(forceDiagnostic),
      exitAfterMs_(exitAfterMs) {}

Application::~Application() {
    Shutdown();
}

int Application::Run() {
    if (!Initialize()) return 1;
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    Shutdown();
    return static_cast<int>(message.wParam);
}

bool Application::Initialize() {
    instance_ = this;
    SetConsoleCtrlHandler(ConsoleControlHandler, TRUE);
    SetUnhandledExceptionFilter(UnhandledExceptionHandler);

    instanceMutex_ = CreateMutexW(
        nullptr,
        FALSE,
        L"Local\\EdgeGestureCore.Native.Singleton");
    if (!instanceMutex_ || GetLastError() == ERROR_ALREADY_EXISTS) {
        MessageBoxW(
            nullptr,
            L"EdgeGestureCore is already running.",
            L"EdgeGestureCore",
            MB_OK | MB_ICONINFORMATION);
        return false;
    }

    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    comInitialized_ = SUCCEEDED(comResult);
    if (FAILED(comResult) && comResult != RPC_E_CHANGED_MODE) {
        Logger::Instance().Error("CoInitializeEx failed");
        return false;
    }
    CoInitializeSecurity(
        nullptr,
        -1,
        nullptr,
        nullptr,
        RPC_C_AUTHN_LEVEL_DEFAULT,
        RPC_C_IMP_LEVEL_IMPERSONATE,
        nullptr,
        EOAC_NONE,
        nullptr);

    try {
        config_ = LoadConfig(configPath_);
        if (std::filesystem::exists(configPath_)) {
            configWriteTime_ = std::filesystem::last_write_time(configPath_);
            configTimestampValid_ = true;
        }
    } catch (const std::exception& error) {
        MessageBoxA(
            nullptr,
            error.what(),
            "EdgeGestureCore config error",
            MB_OK | MB_ICONERROR);
        return false;
    }
    Logger::Instance().SetDiagnostic(config_.diagnostics || forceDiagnostic_);

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.hInstance = GetModuleHandleW(nullptr);
    windowClass.lpfnWndProc = StaticWindowProc;
    windowClass.lpszClassName = kWindowClass;
    if (!RegisterClassExW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        Logger::Instance().Error("RegisterClassExW failed");
        return false;
    }

    window_ = CreateWindowExW(
        0,
        kWindowClass,
        L"EdgeGestureCore",
        0,
        0, 0, 0, 0,
        HWND_MESSAGE,
        nullptr,
        GetModuleHandleW(nullptr),
        this);
    if (!window_) {
        Logger::Instance().Error("CreateWindowExW failed");
        return false;
    }

    if (!suppressor_.Install()) return false;
    actions_ = std::make_unique<ActionDispatcher>(suppressor_, config_);
    gestures_ = std::make_unique<GestureEngine>(config_, *actions_);
    touchpads_ = std::make_unique<HidTouchpadManager>(
        [this](const TouchFrame& frame) {
            if (gestures_) gestures_->OnFrame(frame);
        });
    if (!touchpads_->Register(window_)) return false;
    touchpads_->EnumerateDevices();

    powerNotification_ = RegisterSuspendResumeNotification(
        window_,
        DEVICE_NOTIFY_WINDOW_HANDLE);
    SetTimer(window_, kTimerId, kTimerIntervalMs, nullptr);
    startedAtMs_ = GetTickCount64();
    WarnAboutThreeFingerShellGesture();
    Logger::Instance().Info("EdgeGestureCore started");
    return true;
}

void Application::Shutdown() {
    if (shutdown_) return;
    shutdown_ = true;

    if (window_) KillTimer(window_, kTimerId);
    EmergencyRelease();
    touchpads_.reset();
    gestures_.reset();
    actions_.reset();
    suppressor_.Uninstall();
    if (powerNotification_) {
        UnregisterSuspendResumeNotification(powerNotification_);
        powerNotification_ = nullptr;
    }
    if (window_ && IsWindow(window_)) {
        DestroyWindow(window_);
    }
    window_ = nullptr;
    if (comInitialized_) {
        CoUninitialize();
        comInitialized_ = false;
    }
    if (instanceMutex_) {
        CloseHandle(instanceMutex_);
        instanceMutex_ = nullptr;
    }
    instance_ = nullptr;
}

void Application::EmergencyRelease() {
    if (gestures_) gestures_->Reset();
    if (actions_) actions_->EmergencyRelease();
}

void Application::ReloadConfigIfChanged() {
    std::error_code error;
    if (!std::filesystem::exists(configPath_, error)) return;
    const auto writeTime = std::filesystem::last_write_time(configPath_, error);
    if (error) return;
    if (configTimestampValid_ && writeTime == configWriteTime_) return;

    try {
        Config updated = LoadConfig(configPath_);
        if (gestures_) gestures_->SetConfig(updated);
        if (actions_) actions_->SetConfig(updated);
        config_ = updated;
        configWriteTime_ = writeTime;
        configTimestampValid_ = true;
        Logger::Instance().SetDiagnostic(config_.diagnostics || forceDiagnostic_);
        Logger::Instance().Info("configuration reloaded");
    } catch (const std::exception& exception) {
        Logger::Instance().Error(
            std::string("configuration reload failed: ") + exception.what());
    }
}

void Application::WarnAboutThreeFingerShellGesture() {
    if (!config_.threeFingerDrag.enabled) return;

    DWORD slideEnabled = 1;
    DWORD size = sizeof(slideEnabled);
    const LSTATUS status = RegGetValueW(
        HKEY_CURRENT_USER,
        L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\PrecisionTouchPad",
        L"ThreeFingerSlideEnabled",
        RRF_RT_REG_DWORD,
        nullptr,
        &slideEnabled,
        &size);
    if (status == ERROR_SUCCESS && slideEnabled == 0) return;

    const auto marker = LocalDataDirectory() / L"three-finger-warning.v1";
    if (std::filesystem::exists(marker)) return;
    std::error_code error;
    std::filesystem::create_directories(marker.parent_path(), error);

    MessageBoxW(
        nullptr,
        L"Three-finger drag is enabled in EdgeGestureCore.\n\n"
        L"Windows Settings must set the native three-finger swipe action to "
        L"\"Nothing\". A low-level mouse hook cannot reliably suppress Windows "
        L"Shell touchpad gestures.",
        L"EdgeGestureCore setup",
        MB_OK | MB_ICONWARNING);
    std::ofstream output(marker);
    output << "shown\n";
}

LRESULT Application::WindowProc(
    HWND window,
    UINT message,
    WPARAM wParam,
    LPARAM lParam) {
    switch (message) {
        case WM_INPUT:
            if (touchpads_) touchpads_->HandleInput(reinterpret_cast<HRAWINPUT>(lParam));
            return 0;
        case WM_INPUT_DEVICE_CHANGE:
            if (touchpads_) {
                touchpads_->HandleDeviceChange(
                    wParam,
                    reinterpret_cast<HANDLE>(lParam));
            }
            return 0;
        case WM_TIMER:
            if (wParam == kTimerId) {
                const std::uint64_t nowMs = GetTickCount64();
                if (gestures_) gestures_->Tick(nowMs);
                suppressor_.Tick(nowMs);
                if (exitAfterMs_ > 0 && nowMs - startedAtMs_ >= exitAfterMs_) {
                    PostMessageW(window, WM_CLOSE, 0, 0);
                }
                if (++timerTicks_ >= 100) {
                    timerTicks_ = 0;
                    ReloadConfigIfChanged();
                }
            }
            return 0;
        case WM_POWERBROADCAST:
            if (wParam == PBT_APMSUSPEND) {
                EmergencyRelease();
                if (touchpads_) touchpads_->Reset();
            } else if (wParam == PBT_APMRESUMEAUTOMATIC) {
                if (touchpads_) touchpads_->EnumerateDevices();
            }
            return TRUE;
        case WM_QUERYENDSESSION:
            EmergencyRelease();
            return TRUE;
        case WM_CLOSE:
            DestroyWindow(window);
            return 0;
        case WM_DESTROY:
            window_ = nullptr;
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(window, message, wParam, lParam);
    }
}

LRESULT CALLBACK Application::StaticWindowProc(
    HWND window,
    UINT message,
    WPARAM wParam,
    LPARAM lParam) {
    Application* application = reinterpret_cast<Application*>(
        GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        application = static_cast<Application*>(create->lpCreateParams);
        SetWindowLongPtrW(
            window,
            GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(application));
    }
    if (application) {
        return application->WindowProc(window, message, wParam, lParam);
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

BOOL WINAPI Application::ConsoleControlHandler(DWORD controlType) {
    if (controlType == CTRL_C_EVENT ||
        controlType == CTRL_BREAK_EVENT ||
        controlType == CTRL_CLOSE_EVENT ||
        controlType == CTRL_LOGOFF_EVENT ||
        controlType == CTRL_SHUTDOWN_EVENT) {
        if (instance_ && instance_->window_) {
            PostMessageW(instance_->window_, WM_CLOSE, 0, 0);
            return TRUE;
        }
    }
    return FALSE;
}

LONG WINAPI Application::UnhandledExceptionHandler(EXCEPTION_POINTERS*) {
    if (instance_) instance_->EmergencyRelease();
    return EXCEPTION_CONTINUE_SEARCH;
}

}  // namespace edge
