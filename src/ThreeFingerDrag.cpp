#include "ThreeFingerDrag.h"

#include "Logger.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace edge {
namespace {

constexpr std::size_t kThreeFingers = 3;

}  // namespace

ThreeFingerDrag::ThreeFingerDrag(ThreeFingerDragConfig config)
    : config_(config) {}

void ThreeFingerDrag::SetConfig(const ThreeFingerDragConfig& config) {
    config_ = config;
    Reset();
}

ThreeFingerDrag::Event ThreeFingerDrag::OnFrame(const TouchFrame& frame) {
    if (!config_.enabled) return Reset();

    if (deviceId_ != 0 && deviceId_ != frame.deviceId) {
        Reset();
    }
    deviceId_ = frame.deviceId;

    if (frame.contacts.empty()) {
        blockedUntilRelease_ = false;
        return HandleMissing(0, frame.timestampMs);
    }

    if (frame.contacts.size() == kThreeFingers) {
        if (mode_ == Mode::Dragging && missing_ && config_.allowReleaseAndRestart) {
            missing_ = false;
            releaseDeadlineMs_ = 0;
            ResetCandidate(frame);
            return {EventType::None};
        }
        if (mode_ == Mode::Idle) {
            if (blockedUntilRelease_) return {EventType::None};
            return StartCandidate(frame);
        }
        return ContinueThree(frame);
    }

    if (mode_ == Mode::Candidate || mode_ == Mode::Dragging) {
        return HandleMissing(frame.contacts.size(), frame.timestampMs);
    }
    return {EventType::None};
}

ThreeFingerDrag::Event ThreeFingerDrag::Tick(std::uint64_t nowMs) {
    if (mode_ != Mode::Candidate && mode_ != Mode::Dragging) return {EventType::None};
    if (missing_ && nowMs >= releaseDeadlineMs_) {
        return Stop(false, false);
    }
    if (nowMs > lastFrameMs_ && nowMs - lastFrameMs_ >= config_.inputTimeoutMs) {
        return Stop(mode_ == Mode::Candidate, true);
    }
    return {EventType::None};
}

ThreeFingerDrag::Event ThreeFingerDrag::Reset() {
    return Stop(mode_ == Mode::Candidate, false);
}

bool ThreeFingerDrag::Active() const {
    return mode_ == Mode::Candidate || mode_ == Mode::Dragging;
}

bool ThreeFingerDrag::Candidate() const {
    return mode_ == Mode::Candidate;
}

bool ThreeFingerDrag::Dragging() const {
    return mode_ == Mode::Dragging;
}

void ThreeFingerDrag::FingerCounter::Reset() {
    originalFingers = 0;
    shortDelayFingers = 0;
    longDelayFingers = 0;
    shortDelayMove = 0.0;
    longDelayMove = 0.0;
}

ThreeFingerDrag::Event ThreeFingerDrag::StartCandidate(const TouchFrame& frame) {
    mode_ = Mode::Candidate;
    blockedUntilRelease_ = false;
    missing_ = false;
    releaseDeadlineMs_ = 0;
    fingers_.Reset();
    trust_.clear();
    averagingX_ = 0.0;
    averagingY_ = 0.0;
    averagingCount_ = 0;
    ResetCandidate(frame);
    Logger::Instance().Diagnostic("three-finger candidate");
    return {EventType::CandidateStarted};
}

ThreeFingerDrag::Event ThreeFingerDrag::ContinueThree(const TouchFrame& frame) {
    const auto ids = ContactIds(frame.contacts);
    const bool sameIds = ids == ids_;
    const Point centroid = Centroid(frame.contacts);
    if (!sameIds) {
        if (mode_ == Mode::Dragging) {
            return HandleMissing(frame.contacts.size(), frame.timestampMs);
        }
        ResetCandidate(frame);
        fingers_.Reset();
        return {EventType::None};
    }

    UpdateTrust(frame.contacts, frame.timestampMs);
    const std::uint64_t elapsedMs =
        frame.timestampMs > lastFrameMs_ ? frame.timestampMs - lastFrameMs_ : 1;
    const double longestDistance = HasTrustedContacts()
        ? LongestTrustedDistance(frame.contacts)
        : 0.0;

    if (longestDistance >= config_.stopThreshold) {
        fingers_.shortDelayMove += longestDistance;
        if (fingers_.shortDelayMove >= config_.stopThreshold) {
            fingers_.shortDelayFingers = frame.contacts.size();
            fingers_.shortDelayMove = 0.0;
        }
    }
    if (longestDistance >= config_.stopThreshold) {
        fingers_.longDelayMove += longestDistance;
        if (fingers_.longDelayMove >= config_.startThreshold) {
            fingers_.longDelayFingers = frame.contacts.size();
            fingers_.longDelayMove = 0.0;
            if (fingers_.originalFingers <= 1) {
                fingers_.originalFingers = frame.contacts.size();
            }
        }
    }

    Event event;
    const Point delta{centroid.x - last_.x, centroid.y - last_.y};
    if (mode_ == Mode::Candidate &&
        fingers_.longDelayFingers == kThreeFingers &&
        fingers_.originalFingers == kThreeFingers &&
        Distance(start_, centroid) >= config_.startThreshold) {
        mode_ = Mode::Dragging;
        Logger::Instance().Diagnostic("three-finger drag confirmed");
        event = MoveBy({centroid.x - start_.x, centroid.y - start_.y}, elapsedMs);
        event.type = EventType::DragStarted;
    } else if (mode_ == Mode::Dragging) {
        if (config_.maxFrameMove > 0.0 && Distance({0.0, 0.0}, delta) > config_.maxFrameMove) {
            Logger::Instance().Diagnostic("three-finger drag move discarded by maxFrameMove");
        } else {
            event = MoveBy(delta, elapsedMs);
        }
    }

    previous_.clear();
    for (const auto& contact : frame.contacts) {
        previous_.push_back({contact.id, {contact.x, contact.y}});
    }
    last_ = centroid;
    lastFrameMs_ = frame.timestampMs;
    return event;
}

ThreeFingerDrag::Event ThreeFingerDrag::HandleMissing(
    std::size_t contactCount,
    std::uint64_t nowMs) {
    if (mode_ == Mode::Candidate) {
        return Stop(true, true);
    }
    if (mode_ != Mode::Dragging) return {EventType::None};
    if (contactCount == 0 || config_.releaseDelayMs == 0 || !config_.allowReleaseAndRestart) {
        return Stop(false, false);
    }
    if (!missing_) {
        missing_ = true;
        releaseDeadlineMs_ = nowMs + config_.releaseDelayMs;
        fingers_.shortDelayFingers = contactCount;
    }
    return {EventType::None};
}

ThreeFingerDrag::Event ThreeFingerDrag::Stop(
    bool cancelCandidate,
    bool blockUntilRelease) {
    Event event;
    if (mode_ == Mode::Dragging) {
        event.type = EventType::DragEnded;
    } else if (mode_ == Mode::Candidate && cancelCandidate) {
        event.type = EventType::CandidateCancelled;
    }

    mode_ = Mode::Idle;
    missing_ = false;
    releaseDeadlineMs_ = 0;
    lastFrameMs_ = 0;
    deviceId_ = 0;
    ids_ = {};
    start_ = {};
    last_ = {};
    fingers_.Reset();
    trust_.clear();
    previous_.clear();
    averagingX_ = 0.0;
    averagingY_ = 0.0;
    averagingCount_ = 0;
    blockedUntilRelease_ = blockUntilRelease;
    return event;
}

ThreeFingerDrag::Event ThreeFingerDrag::MoveBy(Point delta, std::uint64_t elapsedMs) {
    const double distance = Distance({0.0, 0.0}, delta);
    const double speedPerMs = distance / std::max<std::uint64_t>(elapsedMs, 1);
    const double acceleration =
        1.0 + config_.acceleration * std::min(2.0, speedPerMs / 0.001);
    delta.x *= config_.speed * acceleration;
    delta.y *= config_.speed * acceleration;

    if (config_.cursorAveraging > 1) {
        averagingX_ += delta.x;
        averagingY_ += delta.y;
        ++averagingCount_;
        if (averagingCount_ < config_.cursorAveraging) {
            return {EventType::None};
        }
        delta.x = averagingX_;
        delta.y = averagingY_;
        averagingX_ = 0.0;
        averagingY_ = 0.0;
        averagingCount_ = 0;
    }

    if (delta.x == 0.0 && delta.y == 0.0) return {EventType::None};
    return {EventType::DragMoved, delta.x, delta.y};
}

void ThreeFingerDrag::ResetCandidate(const TouchFrame& frame) {
    ids_ = ContactIds(frame.contacts);
    start_ = Centroid(frame.contacts);
    last_ = start_;
    lastFrameMs_ = frame.timestampMs;
    previous_.clear();
    for (const auto& contact : frame.contacts) {
        previous_.push_back({contact.id, {contact.x, contact.y}});
    }
    trust_.clear();
    UpdateTrust(frame.contacts, frame.timestampMs);
}

void ThreeFingerDrag::UpdateTrust(
    const std::vector<TouchContact>& contacts,
    std::uint64_t nowMs) {
    trust_.erase(
        std::remove_if(
            trust_.begin(),
            trust_.end(),
            [&contacts](const ContactTrust& entry) {
                return std::none_of(
                    contacts.begin(),
                    contacts.end(),
                    [&entry](const TouchContact& contact) {
                        return contact.id == entry.id;
                    });
            }),
        trust_.end());

    for (const auto& contact : contacts) {
        auto it = std::find_if(
            trust_.begin(),
            trust_.end(),
            [&contact](const ContactTrust& entry) {
                return entry.id == contact.id;
            });
        if (it == trust_.end()) {
            trust_.push_back({contact.id, nowMs, config_.contactQuarantineMs == 0});
            continue;
        }
        if (!it->trusted && nowMs >= it->firstSeenMs &&
            nowMs - it->firstSeenMs >= config_.contactQuarantineMs) {
            it->trusted = true;
        }
    }
}

bool ThreeFingerDrag::SameIds(const std::vector<TouchContact>& contacts) const {
    return ContactIds(contacts) == ids_;
}

bool ThreeFingerDrag::HasTrustedContacts() const {
    return std::any_of(
        trust_.begin(),
        trust_.end(),
        [](const ContactTrust& entry) {
            return entry.trusted;
        });
}

double ThreeFingerDrag::LongestTrustedDistance(
    const std::vector<TouchContact>& contacts) const {
    double longest = 0.0;
    for (const auto& contact : contacts) {
        const auto trust = std::find_if(
            trust_.begin(),
            trust_.end(),
            [&contact](const ContactTrust& entry) {
                return entry.id == contact.id && entry.trusted;
            });
        if (trust == trust_.end()) continue;

        const auto previous = std::find_if(
            previous_.begin(),
            previous_.end(),
            [&contact](const ContactSample& sample) {
                return sample.id == contact.id;
            });
        if (previous == previous_.end()) continue;
        longest = std::max(
            longest,
            Distance(previous->point, {contact.x, contact.y}));
    }
    return longest;
}

ThreeFingerDrag::Point ThreeFingerDrag::Centroid(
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

std::array<std::uint32_t, 3> ThreeFingerDrag::ContactIds(
    const std::vector<TouchContact>& contacts) const {
    std::array<std::uint32_t, 3> ids{};
    for (std::size_t index = 0; index < ids.size() && index < contacts.size(); ++index) {
        ids[index] = contacts[index].id;
    }
    std::sort(ids.begin(), ids.end());
    return ids;
}

double ThreeFingerDrag::Distance(Point first, Point second) {
    return std::hypot(first.x - second.x, first.y - second.y);
}

}  // namespace edge
