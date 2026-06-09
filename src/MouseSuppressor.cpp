#include "MouseSuppressor.h"

#include "InputMarker.h"
#include "Logger.h"

#include <utility>

namespace edge {

MouseSuppressor* MouseSuppressor::instance_ = nullptr;
constexpr std::uint64_t kConfirmedReleaseGraceMs = 80;
constexpr std::uint64_t kCornerButtonGraceMs = 200;

MouseSuppressor::~MouseSuppressor() {
    Uninstall();
}

bool MouseSuppressor::Install() {
    if (hook_) return true;
    instance_ = this;
    hook_ = SetWindowsHookExW(
        WH_MOUSE_LL,
        HookProc,
        GetModuleHandleW(nullptr),
        0);
    if (!hook_) {
        instance_ = nullptr;
        Logger::Instance().Error("SetWindowsHookExW failed: " + std::to_string(GetLastError()));
        return false;
    }
    return true;
}

void MouseSuppressor::Uninstall() {
    ForceEnd();
    if (hook_) {
        UnhookWindowsHookEx(hook_);
        hook_ = nullptr;
    }
    if (instance_ == this) instance_ = nullptr;
}

void MouseSuppressor::BeginCandidate() {
    std::lock_guard lock(mutex_);
    buffered_.clear();
    releaseAfterMs_.store(0, std::memory_order_release);
    state_.store(State::Candidate, std::memory_order_release);
}

void MouseSuppressor::Confirm() {
    std::lock_guard lock(mutex_);
    buffered_.clear();
    releaseAfterMs_.store(0, std::memory_order_release);
    state_.store(State::Confirmed, std::memory_order_release);
}

void MouseSuppressor::CancelAndReplay() {
    std::vector<BufferedEvent> events;
    {
        std::lock_guard lock(mutex_);
        state_.store(State::Disabled, std::memory_order_release);
        releaseAfterMs_.store(0, std::memory_order_release);
        events.swap(buffered_);
    }

    std::vector<INPUT> inputs;
    inputs.reserve(events.size());
    for (const auto& event : events) {
        INPUT input{};
        input.type = INPUT_MOUSE;
        input.mi.dwFlags = event.flags;
        input.mi.mouseData = event.mouseData;
        input.mi.dwExtraInfo = kInjectedInputMarker;
        inputs.push_back(input);
    }
    if (!inputs.empty()) {
        SendInput(
            static_cast<UINT>(inputs.size()),
            inputs.data(),
            sizeof(INPUT));
    }
}

void MouseSuppressor::Discard() {
    std::lock_guard lock(mutex_);
    buffered_.clear();
    state_.store(State::ButtonGrace, std::memory_order_release);
    releaseAfterMs_.store(
        GetTickCount64() + kCornerButtonGraceMs,
        std::memory_order_release);
}

void MouseSuppressor::End() {
    std::lock_guard lock(mutex_);
    buffered_.clear();
    if (state_.load(std::memory_order_relaxed) == State::Confirmed) {
        releaseAfterMs_.store(
            GetTickCount64() + kConfirmedReleaseGraceMs,
            std::memory_order_release);
        return;
    }
    state_.store(State::Disabled, std::memory_order_release);
    releaseAfterMs_.store(0, std::memory_order_release);
}

void MouseSuppressor::ForceEnd() {
    std::lock_guard lock(mutex_);
    state_.store(State::Disabled, std::memory_order_release);
    releaseAfterMs_.store(0, std::memory_order_release);
    buffered_.clear();
}

void MouseSuppressor::Tick(std::uint64_t nowMs) {
    const std::uint64_t deadline = releaseAfterMs_.load(std::memory_order_acquire);
    if (deadline == 0 || nowMs < deadline) return;
    std::lock_guard lock(mutex_);
    if (releaseAfterMs_.load(std::memory_order_relaxed) != 0 &&
        nowMs >= releaseAfterMs_.load(std::memory_order_relaxed)) {
        state_.store(State::Disabled, std::memory_order_release);
        releaseAfterMs_.store(0, std::memory_order_release);
        buffered_.clear();
    }
}

LRESULT CALLBACK MouseSuppressor::HookProc(int code, WPARAM wParam, LPARAM lParam) {
    if (!instance_) return CallNextHookEx(nullptr, code, wParam, lParam);
    return instance_->HandleHook(code, wParam, lParam);
}

LRESULT MouseSuppressor::HandleHook(int code, WPARAM wParam, LPARAM lParam) {
    if (code < 0) return CallNextHookEx(hook_, code, wParam, lParam);

    const State state = state_.load(std::memory_order_acquire);
    if (state == State::Disabled) {
        return CallNextHookEx(hook_, code, wParam, lParam);
    }
    const std::uint64_t deadline = releaseAfterMs_.load(std::memory_order_acquire);
    if (deadline != 0 && GetTickCount64() >= deadline) {
        Tick(GetTickCount64());
        return CallNextHookEx(hook_, code, wParam, lParam);
    }

    const auto& data = *reinterpret_cast<const MSLLHOOKSTRUCT*>(lParam);
    if (data.dwExtraInfo == kInjectedInputMarker) {
        return CallNextHookEx(hook_, code, wParam, lParam);
    }

    if (wParam == WM_MOUSEMOVE) {
        if (state == State::ButtonGrace) {
            return CallNextHookEx(hook_, code, wParam, lParam);
        }
        return 1;
    }

    BufferedEvent event;
    if (!TranslateMessage(wParam, data, event)) {
        return CallNextHookEx(hook_, code, wParam, lParam);
    }

    if (state == State::Candidate) {
        std::lock_guard lock(mutex_);
        if (state_.load(std::memory_order_relaxed) == State::Candidate) {
            buffered_.push_back(event);
        }
    }
    return 1;
}

bool MouseSuppressor::TranslateMessage(
    WPARAM message,
    const MSLLHOOKSTRUCT& data,
    BufferedEvent& event) {
    switch (message) {
        case WM_LBUTTONDOWN: event.flags = MOUSEEVENTF_LEFTDOWN; break;
        case WM_LBUTTONUP: event.flags = MOUSEEVENTF_LEFTUP; break;
        case WM_RBUTTONDOWN: event.flags = MOUSEEVENTF_RIGHTDOWN; break;
        case WM_RBUTTONUP: event.flags = MOUSEEVENTF_RIGHTUP; break;
        case WM_MBUTTONDOWN: event.flags = MOUSEEVENTF_MIDDLEDOWN; break;
        case WM_MBUTTONUP: event.flags = MOUSEEVENTF_MIDDLEUP; break;
        case WM_XBUTTONDOWN:
            event.flags = MOUSEEVENTF_XDOWN;
            event.mouseData = HIWORD(data.mouseData);
            break;
        case WM_XBUTTONUP:
            event.flags = MOUSEEVENTF_XUP;
            event.mouseData = HIWORD(data.mouseData);
            break;
        case WM_MOUSEWHEEL:
            event.flags = MOUSEEVENTF_WHEEL;
            event.mouseData = static_cast<DWORD>(
                static_cast<LONG>(static_cast<SHORT>(HIWORD(data.mouseData))));
            break;
        case WM_MOUSEHWHEEL:
            event.flags = MOUSEEVENTF_HWHEEL;
            event.mouseData = static_cast<DWORD>(
                static_cast<LONG>(static_cast<SHORT>(HIWORD(data.mouseData))));
            break;
        default:
            return false;
    }
    return true;
}

}  // namespace edge
