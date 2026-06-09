#pragma once

#include <Windows.h>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

namespace edge {

class MouseSuppressor {
public:
    MouseSuppressor() = default;
    ~MouseSuppressor();

    bool Install();
    void Uninstall();
    void BeginCandidate();
    void Confirm();
    void CancelAndReplay();
    void Discard();
    void End();
    void ForceEnd();
    void Tick(std::uint64_t nowMs);

private:
    enum class State {
        Disabled,
        Candidate,
        Confirmed,
        ButtonGrace,
    };

    struct BufferedEvent {
        DWORD flags = 0;
        DWORD mouseData = 0;
    };

    static LRESULT CALLBACK HookProc(int code, WPARAM wParam, LPARAM lParam);
    LRESULT HandleHook(int code, WPARAM wParam, LPARAM lParam);
    static bool TranslateMessage(WPARAM message, const MSLLHOOKSTRUCT& data, BufferedEvent& event);

    static MouseSuppressor* instance_;
    HHOOK hook_ = nullptr;
    std::atomic<State> state_{State::Disabled};
    std::atomic<std::uint64_t> releaseAfterMs_{0};
    std::mutex mutex_;
    std::vector<BufferedEvent> buffered_;
};

}  // namespace edge
