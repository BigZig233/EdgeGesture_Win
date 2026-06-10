#include "GestureEngine.h"

#include "Logger.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace edge {

GestureEngine::GestureEngine(Config config, IGestureSink& sink)
    : config_(std::move(config)), sink_(sink) {}

void GestureEngine::SetConfig(const Config& config) {
    Reset();
    config_ = config;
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
        if (mode_ == Mode::ThreeCandidate || mode_ == Mode::ThreeDragging) {
            StopThree(mode_ == Mode::ThreeCandidate);
        } else {
            FinishSingle(frame.timestampMs);
        }
        sequenceActive_ = false;
        sequenceRegion_ = Region::Other;
        threeBlockedUntilRelease_ = false;
        activeDevice_ = 0;
        return;
    }

    if (frame.contacts.size() == 3 && config_.threeFingerDrag.enabled) {
        if (mode_ == Mode::ThreeDragging && threeMissing_) {
            threeMissing_ = false;
            threeReleaseDeadlineMs_ = 0;
            threeIds_ = ContactIds(frame.contacts);
            threeLast_ = Centroid(frame.contacts);
            threeLastFrameMs_ = frame.timestampMs;
            return;
        }
        if (mode_ != Mode::ThreeCandidate && mode_ != Mode::ThreeDragging) {
            if (threeBlockedUntilRelease_) return;
            if (mode_ == Mode::EdgeCandidate) {
                sink_.CancelSuppression();
            } else if (mode_ == Mode::CornerCandidate) {
                sink_.DiscardSuppression();
            } else if (mode_ == Mode::EdgeActive) {
                sink_.EndEdgeAction(activeAction_);
                sink_.EndSuppression();
            }
            mode_ = Mode::Idle;
            StartThree(frame);
        } else {
            ContinueThree(frame);
        }
        sequenceActive_ = true;
        return;
    }

    if (mode_ == Mode::ThreeCandidate || mode_ == Mode::ThreeDragging) {
        HandleThreeMissing(frame.contacts.size(), frame.timestampMs);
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

void GestureEngine::StartThree(const TouchFrame& frame) {
    lastTap_.valid = false;
    mode_ = Mode::ThreeCandidate;
    sequenceRegion_ = Region::Other;
    threeIds_ = ContactIds(frame.contacts);
    threeStart_ = Centroid(frame.contacts);
    threeLast_ = threeStart_;
    threeLastFrameMs_ = frame.timestampMs;
    threeReleaseDeadlineMs_ = 0;
    threeMissing_ = false;
    sink_.BeginSuppression();
    Logger::Instance().Diagnostic("three-finger candidate");
}

void GestureEngine::ContinueThree(const TouchFrame& frame) {
    const auto ids = ContactIds(frame.contacts);
    const Point centroid = Centroid(frame.contacts);
    if (ids != threeIds_) {
        if (mode_ == Mode::ThreeDragging) {
            HandleThreeMissing(frame.contacts.size(), frame.timestampMs);
            return;
        }
        threeIds_ = ids;
        threeStart_ = centroid;
        threeLast_ = centroid;
        threeLastFrameMs_ = frame.timestampMs;
        return;
    }

    const std::uint64_t elapsedMs =
        frame.timestampMs > threeLastFrameMs_ ? frame.timestampMs - threeLastFrameMs_ : 1;
    const Point delta{centroid.x - threeLast_.x, centroid.y - threeLast_.y};
    if (mode_ == Mode::ThreeCandidate &&
        Distance(threeStart_, centroid) >= config_.threeFingerDrag.startThreshold) {
        mode_ = Mode::ThreeDragging;
        sink_.ConfirmSuppression();
        sink_.BeginDrag();
        const double speedPerMs = Distance(threeLast_, centroid) / elapsedMs;
        const double acceleration =
            1.0 + config_.threeFingerDrag.acceleration * std::min(2.0, speedPerMs / 0.001);
        sink_.MoveDrag(
            (centroid.x - threeStart_.x) * config_.threeFingerDrag.speed * acceleration,
            (centroid.y - threeStart_.y) * config_.threeFingerDrag.speed * acceleration);
        Logger::Instance().Diagnostic("three-finger drag confirmed");
    } else if (mode_ == Mode::ThreeDragging) {
        const double speedPerMs = Distance(threeLast_, centroid) / elapsedMs;
        const double acceleration =
            1.0 + config_.threeFingerDrag.acceleration * std::min(2.0, speedPerMs / 0.001);
        sink_.MoveDrag(
            delta.x * config_.threeFingerDrag.speed * acceleration,
            delta.y * config_.threeFingerDrag.speed * acceleration);
    }
    threeLast_ = centroid;
    threeLastFrameMs_ = frame.timestampMs;
}

void GestureEngine::HandleThreeMissing(
    std::size_t contactCount,
    std::uint64_t nowMs) {
    if (mode_ == Mode::ThreeCandidate) {
        sink_.CancelSuppression();
        mode_ = Mode::Idle;
        threeBlockedUntilRelease_ = true;
        return;
    }
    if (mode_ != Mode::ThreeDragging) return;
    if (contactCount == 0 || config_.threeFingerDrag.releaseDelayMs == 0) {
        StopThree(false);
        return;
    }
    if (!threeMissing_) {
        threeMissing_ = true;
        threeReleaseDeadlineMs_ = nowMs + config_.threeFingerDrag.releaseDelayMs;
    }
}

void GestureEngine::StopThree(bool cancelCandidate) {
    if (mode_ == Mode::ThreeDragging) {
        sink_.EndDrag();
        sink_.EndSuppression();
    } else if (mode_ == Mode::ThreeCandidate) {
        if (cancelCandidate) sink_.CancelSuppression();
        else sink_.EndSuppression();
    }
    mode_ = Mode::Idle;
    threeMissing_ = false;
    threeReleaseDeadlineMs_ = 0;
}

void GestureEngine::Tick(std::uint64_t nowMs) {
    ExpireLastTap(nowMs);
    if (mode_ != Mode::ThreeCandidate && mode_ != Mode::ThreeDragging) return;
    if (threeMissing_ && nowMs >= threeReleaseDeadlineMs_) {
        StopThree(false);
        return;
    }
    if (nowMs > threeLastFrameMs_ &&
        nowMs - threeLastFrameMs_ >= config_.threeFingerDrag.inputTimeoutMs) {
        StopThree(mode_ == Mode::ThreeCandidate);
        threeBlockedUntilRelease_ = true;
    }
}

void GestureEngine::Reset() {
    if (mode_ == Mode::EdgeActive) {
        sink_.EndEdgeAction(activeAction_);
        sink_.EndSuppression();
    } else if (mode_ == Mode::EdgeCandidate) {
        sink_.CancelSuppression();
    } else if (mode_ == Mode::CornerCandidate) {
        sink_.DiscardSuppression();
    } else if (mode_ == Mode::ThreeDragging) {
        sink_.EndDrag();
        sink_.EndSuppression();
    } else if (mode_ == Mode::ThreeCandidate) {
        sink_.CancelSuppression();
    }
    mode_ = Mode::Idle;
    sequenceRegion_ = Region::Other;
    sequenceActive_ = false;
    threeBlockedUntilRelease_ = false;
    activeDevice_ = 0;
    activeAction_ = ActionType::None;
    threeMissing_ = false;
    threeReleaseDeadlineMs_ = 0;
}

GestureEngine::Point GestureEngine::Centroid(
    const std::vector<TouchContact>& contacts) const {
    Point result;
    for (const auto& contact : contacts) {
        result.x += contact.x;
        result.y += contact.y;
    }
    if (!contacts.empty()) {
        result.x /= contacts.size();
        result.y /= contacts.size();
    }
    return result;
}

std::array<std::uint32_t, 3> GestureEngine::ContactIds(
    const std::vector<TouchContact>& contacts) const {
    std::array<std::uint32_t, 3> ids{};
    for (std::size_t index = 0; index < ids.size() && index < contacts.size(); ++index) {
        ids[index] = contacts[index].id;
    }
    std::sort(ids.begin(), ids.end());
    return ids;
}

double GestureEngine::Distance(Point first, Point second) {
    return std::hypot(first.x - second.x, first.y - second.y);
}

}  // namespace edge
