#pragma once

#include "Config.h"
#include "ThreeFingerDrag.h"
#include "TouchTypes.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace edge {

class IGestureSink {
public:
    virtual ~IGestureSink() = default;

    virtual void BeginSuppression() = 0;
    virtual void ConfirmSuppression() = 0;
    virtual void CancelSuppression() = 0;
    virtual void DiscardSuppression() = 0;
    virtual void EndSuppression() = 0;

    virtual void BeginEdgeAction(ActionType action) = 0;
    virtual void AdjustEdgeAction(ActionType action, double amount) = 0;
    virtual void EndEdgeAction(ActionType action) = 0;
    virtual void TriggerAction(ActionType action) = 0;

    virtual void BeginDrag() = 0;
    virtual void MoveDrag(double normalizedDx, double normalizedDy) = 0;
    virtual void EndDrag() = 0;
};

class GestureEngine {
public:
    GestureEngine(Config config, IGestureSink& sink);

    void SetConfig(const Config& config);
    void OnFrame(const TouchFrame& frame);
    void Tick(std::uint64_t nowMs);
    void Reset();

    Region activeRegion() const { return sequenceRegion_; }

private:
    enum class Mode {
        Idle,
        EdgeCandidate,
        EdgeActive,
        CornerCandidate,
    };

    struct Point {
        double x = 0.0;
        double y = 0.0;
    };

    struct LastTap {
        Region region = Region::Other;
        std::uint64_t timestampMs = 0;
        bool valid = false;
    };

    Region Classify(const TouchContact& contact) const;
    ActionType ActionFor(Region region) const;
    void ExpireLastTap(std::uint64_t nowMs);
    void StartSingle(const TouchContact& contact, std::uint64_t nowMs);
    void ContinueSingle(const TouchContact& contact, std::uint64_t nowMs);
    void FinishSingle(std::uint64_t nowMs);
    void ApplyThreeEvent(const ThreeFingerDrag::Event& event);
    static double Distance(Point first, Point second);

    Config config_;
    IGestureSink& sink_;
    ThreeFingerDrag threeFingerDrag_;
    Mode mode_ = Mode::Idle;
    Region sequenceRegion_ = Region::Other;
    bool sequenceActive_ = false;
    std::uintptr_t activeDevice_ = 0;

    std::uint32_t trackedContactId_ = 0;
    Point startPoint_;
    Point lastPoint_;
    std::uint64_t touchStartMs_ = 0;
    ActionType activeAction_ = ActionType::None;
    LastTap lastTap_;
};

}  // namespace edge
