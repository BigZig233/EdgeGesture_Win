#pragma once

#include "Actions.h"
#include "Config.h"
#include "GestureEngine.h"
#include "HidTouchpad.h"
#include "MouseSuppressor.h"

#include <Windows.h>

#include <filesystem>
#include <memory>

namespace edge {

class Application {
public:
    Application(
        std::filesystem::path configPath,
        bool forceDiagnostic,
        std::uint32_t exitAfterMs = 0);
    ~Application();

    int Run();
    void EmergencyRelease();

private:
    bool Initialize();
    void Shutdown();
    void ReloadConfigIfChanged();
    void WarnAboutThreeFingerShellGesture();
    LRESULT WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK StaticWindowProc(
        HWND window,
        UINT message,
        WPARAM wParam,
        LPARAM lParam);
    static BOOL WINAPI ConsoleControlHandler(DWORD controlType);
    static LONG WINAPI UnhandledExceptionHandler(EXCEPTION_POINTERS*);

    std::filesystem::path configPath_;
    bool forceDiagnostic_ = false;
    std::uint32_t exitAfterMs_ = 0;
    std::uint64_t startedAtMs_ = 0;
    Config config_;
    std::filesystem::file_time_type configWriteTime_{};
    bool configTimestampValid_ = false;

    HWND window_ = nullptr;
    HPOWERNOTIFY powerNotification_ = nullptr;
    HANDLE instanceMutex_ = nullptr;
    bool comInitialized_ = false;
    bool shutdown_ = false;
    std::uint32_t timerTicks_ = 0;

    MouseSuppressor suppressor_;
    std::unique_ptr<ActionDispatcher> actions_;
    std::unique_ptr<GestureEngine> gestures_;
    std::unique_ptr<HidTouchpadManager> touchpads_;

    static Application* instance_;
};

}  // namespace edge
