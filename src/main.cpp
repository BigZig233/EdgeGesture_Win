#include "App.h"
#include "Logger.h"
#include "SelfTests.h"

#include <Windows.h>
#include <shellapi.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace {

void OpenConsole() {
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) AllocConsole();
    FILE* stream = nullptr;
    freopen_s(&stream, "CONOUT$", "w", stdout);
    freopen_s(&stream, "CONOUT$", "w", stderr);
}

std::filesystem::path ExecutablePath() {
    std::wstring buffer(32768, L'\0');
    const DWORD length = GetModuleFileNameW(
        nullptr,
        buffer.data(),
        static_cast<DWORD>(buffer.size()));
    buffer.resize(length);
    return std::filesystem::path(buffer);
}

std::filesystem::path LogPath() {
    wchar_t buffer[32768]{};
    const DWORD length = GetEnvironmentVariableW(
        L"LOCALAPPDATA",
        buffer,
        static_cast<DWORD>(std::size(buffer)));
    if (length > 0 && length < std::size(buffer)) {
        return std::filesystem::path(buffer) /
            L"EdgeGestureCore" / L"edge-gesture.log";
    }
    return ExecutablePath().parent_path() / L"edge-gesture.log";
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int argumentCount = 0;
    LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &argumentCount);

    bool diagnostic = false;
    bool selfTest = false;
    bool volumeTest = false;
    int brightnessTest = -1;
    std::uint32_t exitAfterMs = 0;
    std::filesystem::path configPath =
        ExecutablePath().parent_path() / L"edge-gestures.json";
    for (int index = 1; index < argumentCount; ++index) {
        const std::wstring argument = arguments[index];
        if (argument == L"--diagnostic") {
            diagnostic = true;
        } else if (argument == L"--self-test") {
            selfTest = true;
        } else if (argument == L"--config" && index + 1 < argumentCount) {
            configPath = arguments[++index];
        } else if (argument == L"--exit-after-ms" && index + 1 < argumentCount) {
            exitAfterMs = static_cast<std::uint32_t>(
                std::wcstoul(arguments[++index], nullptr, 10));
        } else if (argument == L"--brightness-test" && index + 1 < argumentCount) {
            brightnessTest = static_cast<int>(
                std::wcstol(arguments[++index], nullptr, 10));
        } else if (argument == L"--volume-test") {
            volumeTest = true;
        } else if (argument == L"--help") {
            MessageBoxW(
                nullptr,
                L"EdgeGestureCore options:\n"
                L"  --diagnostic       Open a console and enable HID diagnostics\n"
                L"  --config <path>    Load a specific JSON configuration\n"
                L"  --self-test        Run gesture engine tests and exit\n"
                L"  --brightness-test N Set brightness to N and verify it\n"
                L"  --volume-test      Trigger the Windows volume flyout\n"
                L"  --exit-after-ms N  Exit after N ms (startup diagnostics)",
                L"EdgeGestureCore",
                MB_OK | MB_ICONINFORMATION);
            LocalFree(arguments);
            return 0;
        }
    }
    LocalFree(arguments);

    const bool consoleEnabled =
        diagnostic || selfTest || brightnessTest >= 0 || volumeTest;
    if (consoleEnabled) OpenConsole();
    edge::Logger::Instance().Initialize(LogPath(), consoleEnabled);
    if (selfTest) return edge::RunSelfTests();
    if (brightnessTest >= 0) {
        return edge::RunBrightnessTest(brightnessTest) ? 0 : 1;
    }
    if (volumeTest) return edge::RunVolumeFlyoutTest() ? 0 : 1;

    edge::Application application(configPath, diagnostic, exitAfterMs);
    return application.Run();
}
