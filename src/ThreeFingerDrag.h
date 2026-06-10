#pragma once

#include "Config.h"
#include "TouchTypes.h"

#include <array>
#include <cstdint>
#include <vector>

namespace edge {

class ThreeFingerDrag {
public:
    enum class EventType {
        None,
        CandidateStarted,
        CandidateCancelled,
        DragStarted,
        DragMoved,
        DragEnded,
    };

    struct Event {
        EventType type = EventType::None;
        double dx = 0.0;
        double dy = 0.0;
    };

    explicit ThreeFingerDrag(ThreeFingerDragConfig config = {});

    void SetConfig(const ThreeFingerDragConfig& config);
    Event OnFrame(const TouchFrame& frame);
    Event Tick(std::uint64_t nowMs);
    Event Reset();

    bool Active() const;
    bool Candidate() const;
    bool Dragging() const;
    bool BlockedUntilRelease() const { return blockedUntilRelease_; }
    void ClearBlock() { blockedUntilRelease_ = false; }

private:
    enum class Mode {
        Idle,
        Candidate,
        Dragging,
    };

    struct Point {
        double x = 0.0;
        double y = 0.0;
    };

    struct ContactSample {
        std::uint32_t id = 0;
        Point point;
    };

    struct FingerCounter {
        std::size_t originalFingers = 0;
        std::size_t shortDelayFingers = 0;
        std::size_t longDelayFingers = 0;
        double shortDelayMove = 0.0;
        double longDelayMove = 0.0;

        void Reset();
    };

    struct ContactTrust {
        std::uint32_t id = 0;
        std::uint64_t firstSeenMs = 0;
        bool trusted = false;
    };

    Event StartCandidate(const TouchFrame& frame);
    Event ContinueThree(const TouchFrame& frame);
    Event HandleMissing(std::size_t contactCount, std::uint64_t nowMs);
    Event Stop(bool cancelCandidate, bool blockUntilRelease);
    Event MoveBy(Point delta, std::uint64_t elapsedMs);

    void ResetCandidate(const TouchFrame& frame);
    void UpdateTrust(const std::vector<TouchContact>& contacts, std::uint64_t nowMs);
    bool SameIds(const std::vector<TouchContact>& contacts) const;
    bool HasTrustedContacts() const;
    double LongestTrustedDistance(const std::vector<TouchContact>& contacts) const;
    Point Centroid(const std::vector<TouchContact>& contacts) const;
    std::array<std::uint32_t, 3> ContactIds(const std::vector<TouchContact>& contacts) const;
    static double Distance(Point first, Point second);

    ThreeFingerDragConfig config_;
    Mode mode_ = Mode::Idle;
    bool blockedUntilRelease_ = false;
    bool missing_ = false;
    std::uint64_t releaseDeadlineMs_ = 0;
    std::uint64_t lastFrameMs_ = 0;
    std::uint64_t deviceId_ = 0;
    std::array<std::uint32_t, 3> ids_{};
    Point start_;
    Point last_;
    FingerCounter fingers_;
    std::vector<ContactTrust> trust_;
    std::vector<ContactSample> previous_;
    double averagingX_ = 0.0;
    double averagingY_ = 0.0;
    std::uint32_t averagingCount_ = 0;
};

}  // namespace edge
