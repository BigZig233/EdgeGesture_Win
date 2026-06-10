#pragma once

#include "TouchTypes.h"

#include <filesystem>
#include <string>

namespace edge {

struct RegionConfig {
    bool leftEdgeEnabled = true;
    bool rightEdgeEnabled = true;
    bool leftTopCornerEnabled = true;
    bool rightTopCornerEnabled = true;
    double edgeWidth = 0.10;
    double topCornerWidth = 0.20;
    double topCornerHeight = 0.22;
};

struct EdgeGestureConfig {
    double activationDistance = 0.03;
    double verticalDominance = 1.35;
    double horizontalCancelDistance = 0.025;
    double lateralTolerance = 0.04;
    double deadZone = 0.0005;
    double brightnessSensitivity = 100.0;
    double brightnessStepPercent = 2.0;
    double volumeSensitivity = 0.5;
    int leftDirection = 1;
    int rightDirection = 1;
    std::uint32_t brightnessThrottleMs = 50;
};

struct DoubleTapConfig {
    std::uint32_t intervalMs = 350;
    double maxMove = 0.035;
};

struct ThreeFingerDragConfig {
    bool enabled = true;
    double startThreshold = 0.012;
    double stopThreshold = 0.003;
    std::uint32_t releaseDelayMs = 500;
    bool allowReleaseAndRestart = true;
    std::uint32_t contactQuarantineMs = 40;
    std::uint32_t inputTimeoutMs = 800;
    double speed = 1.0;
    double acceleration = 0.35;
    std::uint32_t cursorAveraging = 1;
    double maxFrameMove = 0.0;
    MouseButton button = MouseButton::Left;
};

struct ActionMapConfig {
    ActionType leftEdge = ActionType::Brightness;
    ActionType rightEdge = ActionType::Volume;
    ActionType leftTopCorner = ActionType::CtrlF12;
    ActionType rightTopCorner = ActionType::EdgeCtrlW;
};

struct Config {
    RegionConfig regions;
    EdgeGestureConfig edge;
    DoubleTapConfig doubleTap;
    ThreeFingerDragConfig threeFingerDrag;
    ActionMapConfig actions;
    bool diagnostics = false;
};

Config LoadConfig(const std::filesystem::path& path);
ActionType ParseAction(const std::string& value);
MouseButton ParseMouseButton(const std::string& value);

}  // namespace edge
