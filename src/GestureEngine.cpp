#include "GestureEngine.h"

#include "Logger.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace edge {

GestureEngine::GestureEngine(Config config, IGestureSink& sink)
    : config_(std::move(config)),
      sink_(sink),
      threeFingerDrag_(config_.threeFingerDrag) {}

void GestureEngine::SetConfig(const Config& config) {
    Reset();
    config_ = config;
    threeFingerDrag_.SetConfig(config_.threeFingerDrag);
}

Region GestureEngine::Classify(const TouchContact& contact) const {
    const bool inTop = contact.y <= config_.regions.topCornerHeight;
    if (inTop && contact.x <= config_.regions.topCornerWidth &&
        config_.regions.leftTopCornerEnabled) {
        return Region::LeftTopCorner;
    }
    if (inTop && contact.x >= 1.0 - config_.regions.topCornerWidth &&
        config_.regions.rightTopCornerEnabled) {
        return Region::RightTopCorner;
    }
    if (contact.x <= config_.regions.edgeWidth && config_.regions.leftEdgeEnabled) {
        return Region::LeftEdge;
    }
    if (contact.x >= 1.0 - config_.regions.edgeWidth && config_.regions.rightEdgeEnabled) {
        return Region::RightEdge;
    }
    return Region::Other;
}

ActionType GestureEngine::ActionFor(Region region) const {
    switch (region) {
        case Region::LeftEdge: return config_.actions.leftEdge;
        case Region::RightEdge: return config_.actions.rightEdge;
        case Region::LeftTopCorner: return config_.actions.leftTopCorner;
        case Region::RightTopCorner: return config_.actions.rightTopCorner;
        default: return ActionType::None;
    }
}

void GestureEngine::ExpireLastTap(std::uint64_t nowMs) {
    if (!lastTap_.valid) return;
    if (nowMs < lastTap_.timestampMs ||
        nowMs - lastTap_.timestampMs > config_.doubleTap.intervalMs) {
        lastTap_.valid = false;
    }
}

void GestureEngine::OnFrame(const TouchFrame& frame) {
    if (activeDevice_ != 0 && activeDevice_ != frame.deviceId) {
        Reset();
    }
    activeDevice_ = frame.deviceId;

    std::ostringstream diagnostic;
    diagnostic << "frame device=" << frame.deviceId
               << " contacts=" << frame.contacts.size()
               << " reported=" << frame.reportedContactCount;
    for (const auto& contact : frame.contacts) {
        diagnostic << " [id=" << contact.id << " x=" << contact.x
                   << " y=" << contact.y << ']';
    }
    Logger::Instance().Diagnostic(diagnostic.str());

    if (frame.contacts.empty()) {
        if (threeFingerDrag_.Active()) {
            ApplyThreeEvent(threeFingerDrag_.OnFrame(frame));
        } else {
            FinishSingle(frame.timestampMs);
        }
        sequenceActive_ = false;
        sequenceRegion_ = Region::Other;
        activeDevice_ = 0;
        return;
    }

    if (threeFingerDrag_.Active() ||
        (frame.contacts.size() == 3 && config_.threeFingerDrag.enabled)) {
        if (!threeFingerDrag_.Active()) {
            if (threeFingerDrag_.BlockedUntilRelease()) return;
            if (mode_ == Mode::EdgeCandidate) {
                sink_.CancelSuppression();
            } else if (mode_ == Mode::CornerCandidate) {
                sink_.DiscardSuppression();
            } else if (mode_ == Mode::EdgeActive) {
                sink_.EndEdgeAction(activeAction_);
                sink_.EndSuppression();
            }
            mode_ = Mode::Idle;
        }
        ApplyThreeEvent(threeFingerDrag_.OnFrame(frame));
        sequenceActive_ = true;
        return;
    }

    if (!sequenceActive_) {
        sequenceActive_ = true;
        if (frame.contacts.size() == 1) {
            StartSingle(frame.contacts.front(), frame.timestampMs);
        } else {
            sequenceRegion_ = Region::Other;
        }
        return;
    }

    if (frame.contacts.size() == 1 &&
        (mode_ == Mode::EdgeCandidate || mode_ == Mode::EdgeActive ||
         mode_ == Mode::CornerCandidate)) {
        ContinueSingle(frame.contacts.front(), frame.timestampMs);
    } else if (frame.contacts.size() != 1) {
        if (mode_ == Mode::EdgeCandidate) {
            sink_.CancelSuppression();
            mode_ = Mode::Idle;
        } else if (mode_ == Mode::CornerCandidate) {
            sink_.DiscardSuppression();
            lastTap_.valid = false;
            mode_ = Mode::Idle;
        } else if (mode_ == Mode::EdgeActive) {
            sink_.EndEdgeAction(activeAction_);
            sink_.EndSuppression();
            mode_ = Mode::Idle;
        }
    }
}

void GestureEngine::StartSingle(const TouchContact& contact, std::uint64_t nowMs) {
    ExpireLastTap(nowMs);
    sequenceRegion_ = Classify(contact);
    if (lastTap_.valid && lastTap_.region != sequenceRegion_) {
        lastTap_.valid = false;
    }
    activeAction_ = ActionFor(sequenceRegion_);
    trackedContactId_ = contact.id;
    startPoint_ = {contact.x, contact.y};
    lastPoint_ = startPoint_;
    touchStartMs_ = nowMs;

    if (sequenceRegion_ == Region::Other || activeAction_ == ActionType::None) {
        mode_ = Mode::Idle;
        return;
    }

    sink_.BeginSuppression();
    if (sequenceRegion_ == Region::LeftEdge || sequenceRegion_ == Region::RightEdge) {
        mode_ = Mode::EdgeCandidate;
    } else {
        mode_ = Mode::CornerCandidate;
    }
    Logger::Instance().Diagnostic(
        std::string("candidate region=") + ToString(sequenceRegion_));
}

void GestureEngine::ContinueSingle(
    const TouchContact& contact,
    std::uint64_t) {
    if (contact.id != trackedContactId_) {
        if (mode_ == Mode::EdgeActive) {
            sink_.EndEdgeAction(activeAction_);
            sink_.EndSuppression();
        } else if (mode_ == Mode::CornerCandidate) {
            sink_.DiscardSuppression();
        } else {
            sink_.CancelSuppression();
        }
        mode_ = Mode::Idle;
        return;
    }

    const Point current{contact.x, contact.y};
    const double totalDx = current.x - startPoint_.x;
    const double totalDy = current.y - startPoint_.y;

    if (mode_ == Mode::CornerCandidate) {
        if (Distance(startPoint_, current) / std::sqrt(2.0) > config_.doubleTap.maxMove) {
            sink_.DiscardSuppression();
            lastTap_.valid = false;
            mode_ = Mode::Idle;
        }
        lastPoint_ = current;
        return;
    }

    if (mode_ == Mode::EdgeCandidate) {
        const double absDx = std::abs(totalDx);
        const double absDy = std::abs(totalDy);
        const bool horizontalIntent =
            absDx >= config_.edge.horizontalCancelDistance && absDx > absDy;
        if (horizontalIntent ||
            (absDx > config_.edge.lateralTolerance && absDx > absDy)) {
            sink_.CancelSuppression();
            mode_ = Mode::Idle;
            return;
        }
        if (absDy >= config_.edge.activationDistance &&
            absDy >= absDx * config_.edge.verticalDominance) {
            mode_ = Mode::EdgeActive;
            sink_.ConfirmSuppression();
            sink_.BeginEdgeAction(activeAction_);
            const int direction = sequenceRegion_ == Region::LeftEdge
                ? config_.edge.leftDirection
                : config_.edge.rightDirection;
            const double sensitivity = activeAction_ == ActionType::Brightness
                ? config_.edge.brightnessSensitivity
                : config_.edge.volumeSensitivity;
            sink_.AdjustEdgeAction(activeAction_, -totalDy * sensitivity * direction);
            Logger::Instance().Diagnostic(
                std::string("edge confirmed action=") + ToString(activeAction_));
        }
        lastPoint_ = current;
        return;
    }

    if (mode_ == Mode::EdgeActive) {
        const double deltaY = current.y - lastPoint_.y;
        if (std::abs(deltaY) >= config_.edge.deadZone) {
            const int direction = sequenceRegion_ == Region::LeftEdge
                ? config_.edge.leftDirection
                : config_.edge.rightDirection;
            const double sensitivity = activeAction_ == ActionType::Brightness
                ? config_.edge.brightnessSensitivity
                : config_.edge.volumeSensitivity;
            sink_.AdjustEdgeAction(activeAction_, -deltaY * sensitivity * direction);
        }
        lastPoint_ = current;
    }
}

void GestureEngine::FinishSingle(std::uint64_t nowMs) {
    if (mode_ == Mode::EdgeCandidate) {
        sink_.CancelSuppression();
    } else if (mode_ == Mode::EdgeActive) {
        sink_.EndEdgeAction(activeAction_);
        sink_.EndSuppression();
    } else if (mode_ == Mode::CornerCandidate) {
        const bool isTap =
            Distance(startPoint_, lastPoint_) / std::sqrt(2.0) <= config_.doubleTap.maxMove;
        const std::uint64_t tapInterval =
            lastTap_.valid && touchStartMs_ >= lastTap_.timestampMs
                ? touchStartMs_ - lastTap_.timestampMs
                : 0;
        const bool isDoubleTap =
            isTap && lastTap_.valid && lastTap_.region == sequenceRegion_ &&
            touchStartMs_ >= lastTap_.timestampMs &&
            tapInterval <= config_.doubleTap.intervalMs;
        Logger::Instance().Diagnostic(
            std::string("corner tap region=") + ToString(sequenceRegion_) +
            " tap=" + (isTap ? "true" : "false") +
            " previous=" + (lastTap_.valid ? "true" : "false") +
            " intervalMs=" + std::to_string(tapInterval) +
            " double=" + (isDoubleTap ? "true" : "false"));
        if (isDoubleTap) {
            sink_.ConfirmSuppression();
            sink_.TriggerAction(activeAction_);
            sink_.DiscardSuppression();
            lastTap_.valid = false;
        } else {
            sink_.DiscardSuppression();
            if (isTap) {
                lastTap_ = {sequenceRegion_, nowMs, true};
            }
        }
    }
    mode_ = Mode::Idle;
    activeAction_ = ActionType::None;
}

void GestureEngine::Tick(std::uint64_t nowMs) {
    ExpireLastTap(nowMs);
    ApplyThreeEvent(threeFingerDrag_.Tick(nowMs));
}

void GestureEngine::Reset() {
    if (mode_ == Mode::EdgeActive) {
        sink_.EndEdgeAction(activeAction_);
        sink_.EndSuppression();
    } else if (mode_ == Mode::EdgeCandidate) {
        sink_.CancelSuppression();
    } else if (mode_ == Mode::CornerCandidate) {
        sink_.DiscardSuppression();
    }
    ApplyThreeEvent(threeFingerDrag_.Reset());
    mode_ = Mode::Idle;
    sequenceRegion_ = Region::Other;
    sequenceActive_ = false;
    activeDevice_ = 0;
    activeAction_ = ActionType::None;
}

void GestureEngine::ApplyThreeEvent(const ThreeFingerDrag::Event& event) {
    switch (event.type) {
        case ThreeFingerDrag::EventType::None:
            break;
        case ThreeFingerDrag::EventType::CandidateStarted:
            lastTap_.valid = false;
            sequenceRegion_ = Region::Other;
            sink_.BeginSuppression();
            break;
        case ThreeFingerDrag::EventType::CandidateCancelled:
            sink_.CancelSuppression();
            break;
        case ThreeFingerDrag::EventType::DragStarted:
            sink_.ConfirmSuppression();
            sink_.BeginDrag();
            if (event.dx != 0.0 || event.dy != 0.0) {
                sink_.MoveDrag(event.dx, event.dy);
            }
            break;
        case ThreeFingerDrag::EventType::DragMoved:
            sink_.MoveDrag(event.dx, event.dy);
            break;
        case ThreeFingerDrag::EventType::DragEnded:
            sink_.EndDrag();
            sink_.EndSuppression();
            break;
    }
}

double GestureEngine::Distance(Point first, Point second) {
    return std::hypot(first.x - second.x, first.y - second.y);
}

}  // namespace edge
