#pragma once

#include "Config.h"
#include "GestureEngine.h"
#include "MouseSuppressor.h"

#include <Windows.h>

#include <memory>

namespace edge {

class BrightnessWorker;

bool RunBrightnessTest(int brightness);
bool RunVolumeFlyoutTest();

class ActionDispatcher final : public IGestureSink {
public:
    ActionDispatcher(MouseSuppressor& suppressor, const Config& config);
    ~ActionDispatcher() override;

    void SetConfig(const Config& config);
    void EmergencyRelease();

    void BeginSuppression() override;
    void ConfirmSuppression() override;
    void CancelSuppression() override;
    void DiscardSuppression() override;
    void EndSuppression() override;
    void BeginEdgeAction(ActionType action) override;
    void AdjustEdgeAction(ActionType action, double amount) override;
    void EndEdgeAction(ActionType action) override;
    void TriggerAction(ActionType action) override;
    void BeginDrag() override;
    void MoveDrag(double normalizedDx, double normalizedDy) override;
    void EndDrag() override;

private:
    void AdjustVolume(double amount);
    static void SendShortcut(WORD key);
    static bool ForegroundProcessIsEdge();
    static bool SendMouse(DWORD flags, LONG dx = 0, LONG dy = 0);

    MouseSuppressor& suppressor_;
    Config config_;
    std::unique_ptr<BrightnessWorker> brightness_;
    double volumeKeyAccumulator_ = 0.0;
    bool dragButtonDown_ = false;
    double mouseRemainderX_ = 0.0;
    double mouseRemainderY_ = 0.0;
};

}  // namespace edge
