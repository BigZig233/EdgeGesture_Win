#include "Config.h"

#include "Json.h"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace edge {
namespace {

using Object = json::Value::Object;

const Object* ChildObject(const Object& parent, const char* key) {
    const auto it = parent.find(key);
    if (it == parent.end()) return nullptr;
    if (!it->second.IsObject()) throw std::runtime_error(std::string(key) + " must be an object");
    return &it->second.AsObject();
}

bool ReadBool(const Object& object, const char* key, bool fallback) {
    const auto it = object.find(key);
    if (it == object.end()) return fallback;
    if (!it->second.IsBool()) throw std::runtime_error(std::string(key) + " must be a boolean");
    return it->second.AsBool();
}

double ReadNumber(
    const Object& object,
    const char* key,
    double fallback,
    double minimum,
    double maximum) {
    const auto it = object.find(key);
    if (it == object.end()) return fallback;
    if (!it->second.IsNumber()) throw std::runtime_error(std::string(key) + " must be a number");
    const double value = it->second.AsNumber();
    if (value < minimum || value > maximum) {
        throw std::runtime_error(std::string(key) + " is outside its supported range");
    }
    return value;
}

std::string ReadString(const Object& object, const char* key, const char* fallback) {
    const auto it = object.find(key);
    if (it == object.end()) return fallback;
    if (!it->second.IsString()) throw std::runtime_error(std::string(key) + " must be a string");
    return it->second.AsString();
}

std::uint32_t ReadMilliseconds(
    const Object& object,
    const char* key,
    std::uint32_t fallback,
    std::uint32_t minimum,
    std::uint32_t maximum) {
    const double value = ReadNumber(object, key, fallback, minimum, maximum);
    return static_cast<std::uint32_t>(value);
}

int ReadDirection(const Object& object, const char* key, int fallback) {
    const double value = ReadNumber(object, key, fallback, -1.0, 1.0);
    if (value != -1.0 && value != 1.0) {
        throw std::runtime_error(std::string(key) + " must be -1 or 1");
    }
    return static_cast<int>(value);
}

}  // namespace

ActionType ParseAction(const std::string& value) {
    if (value == "none") return ActionType::None;
    if (value == "brightness") return ActionType::Brightness;
    if (value == "volume") return ActionType::Volume;
    if (value == "ctrl-f12") return ActionType::CtrlF12;
    if (value == "edge-ctrl-w") return ActionType::EdgeCtrlW;
    throw std::runtime_error("unknown action: " + value);
}

MouseButton ParseMouseButton(const std::string& value) {
    if (value == "left") return MouseButton::Left;
    if (value == "right") return MouseButton::Right;
    if (value == "middle") return MouseButton::Middle;
    throw std::runtime_error("unknown mouse button: " + value);
}

Config LoadConfig(const std::filesystem::path& path) {
    Config config;
    if (!std::filesystem::exists(path)) return config;

    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("could not open config file");
    std::ostringstream buffer;
    buffer << input.rdbuf();

    const json::Value root = json::Parse(buffer.str());
    if (!root.IsObject()) throw std::runtime_error("config root must be an object");
    const Object& object = root.AsObject();

    config.diagnostics = ReadBool(object, "diagnostics", config.diagnostics);

    if (const Object* regions = ChildObject(object, "regions")) {
        config.regions.leftEdgeEnabled =
            ReadBool(*regions, "leftEdgeEnabled", config.regions.leftEdgeEnabled);
        config.regions.rightEdgeEnabled =
            ReadBool(*regions, "rightEdgeEnabled", config.regions.rightEdgeEnabled);
        config.regions.leftTopCornerEnabled =
            ReadBool(*regions, "leftTopCornerEnabled", config.regions.leftTopCornerEnabled);
        config.regions.rightTopCornerEnabled =
            ReadBool(*regions, "rightTopCornerEnabled", config.regions.rightTopCornerEnabled);
        config.regions.edgeWidth =
            ReadNumber(*regions, "edgeWidth", config.regions.edgeWidth, 0.01, 0.40);
        config.regions.topCornerWidth =
            ReadNumber(*regions, "topCornerWidth", config.regions.topCornerWidth, 0.01, 0.50);
        config.regions.topCornerHeight =
            ReadNumber(*regions, "topCornerHeight", config.regions.topCornerHeight, 0.01, 0.50);
    }

    if (const Object* edge = ChildObject(object, "edgeGesture")) {
        config.edge.activationDistance =
            ReadNumber(*edge, "activationDistance", config.edge.activationDistance, 0.001, 0.30);
        config.edge.verticalDominance =
            ReadNumber(
                *edge,
                "verticalDominance",
                config.edge.verticalDominance,
                1.0,
                5.0);
        config.edge.horizontalCancelDistance =
            ReadNumber(
                *edge,
                "horizontalCancelDistance",
                config.edge.horizontalCancelDistance,
                0.001,
                0.30);
        config.edge.lateralTolerance =
            ReadNumber(*edge, "lateralTolerance", config.edge.lateralTolerance, 0.001, 0.50);
        config.edge.deadZone =
            ReadNumber(*edge, "deadZone", config.edge.deadZone, 0.0, 0.05);
        config.edge.brightnessSensitivity =
            ReadNumber(*edge, "brightnessSensitivity", config.edge.brightnessSensitivity, 1.0, 500.0);
        config.edge.brightnessStepPercent =
            ReadNumber(
                *edge,
                "brightnessStepPercent",
                config.edge.brightnessStepPercent,
                1.0,
                20.0);
        config.edge.volumeSensitivity =
            ReadNumber(*edge, "volumeSensitivity", config.edge.volumeSensitivity, 0.1, 10.0);
        config.edge.leftDirection =
            ReadDirection(*edge, "leftDirection", config.edge.leftDirection);
        config.edge.rightDirection =
            ReadDirection(*edge, "rightDirection", config.edge.rightDirection);
        config.edge.brightnessThrottleMs =
            ReadMilliseconds(*edge, "brightnessThrottleMs", config.edge.brightnessThrottleMs, 10, 1000);
    }

    if (const Object* taps = ChildObject(object, "doubleTap")) {
        config.doubleTap.intervalMs =
            ReadMilliseconds(*taps, "intervalMs", config.doubleTap.intervalMs, 100, 1000);
        config.doubleTap.maxMove =
            ReadNumber(*taps, "maxMove", config.doubleTap.maxMove, 0.001, 0.20);
    }

    if (const Object* drag = ChildObject(object, "threeFingerDrag")) {
        config.threeFingerDrag.enabled =
            ReadBool(*drag, "enabled", config.threeFingerDrag.enabled);
        config.threeFingerDrag.startThreshold =
            ReadNumber(*drag, "startThreshold", config.threeFingerDrag.startThreshold, 0.001, 0.20);
        config.threeFingerDrag.stopThreshold =
            ReadNumber(*drag, "stopThreshold", config.threeFingerDrag.stopThreshold, 0.0001, 0.20);
        config.threeFingerDrag.releaseDelayMs =
            ReadMilliseconds(*drag, "releaseDelayMs", config.threeFingerDrag.releaseDelayMs, 0, 2000);
        config.threeFingerDrag.allowReleaseAndRestart =
            ReadBool(*drag, "allowReleaseAndRestart", config.threeFingerDrag.allowReleaseAndRestart);
        config.threeFingerDrag.contactQuarantineMs =
            ReadMilliseconds(*drag, "contactQuarantineMs", config.threeFingerDrag.contactQuarantineMs, 0, 200);
        config.threeFingerDrag.inputTimeoutMs =
            ReadMilliseconds(*drag, "inputTimeoutMs", config.threeFingerDrag.inputTimeoutMs, 20, 2000);
        config.threeFingerDrag.speed =
            ReadNumber(*drag, "speed", config.threeFingerDrag.speed, 0.1, 5.0);
        config.threeFingerDrag.acceleration =
            ReadNumber(*drag, "acceleration", config.threeFingerDrag.acceleration, 0.0, 3.0);
        config.threeFingerDrag.cursorAveraging =
            ReadMilliseconds(*drag, "cursorAveraging", config.threeFingerDrag.cursorAveraging, 1, 16);
        config.threeFingerDrag.maxFrameMove =
            ReadNumber(*drag, "maxFrameMove", config.threeFingerDrag.maxFrameMove, 0.0, 0.50);
        config.threeFingerDrag.button =
            ParseMouseButton(ReadString(*drag, "button", ToString(config.threeFingerDrag.button)));
    }

    if (const Object* actions = ChildObject(object, "actions")) {
        config.actions.leftEdge =
            ParseAction(ReadString(*actions, "leftEdge", ToString(config.actions.leftEdge)));
        config.actions.rightEdge =
            ParseAction(ReadString(*actions, "rightEdge", ToString(config.actions.rightEdge)));
        config.actions.leftTopCorner =
            ParseAction(ReadString(*actions, "leftTopCorner", ToString(config.actions.leftTopCorner)));
        config.actions.rightTopCorner =
            ParseAction(ReadString(*actions, "rightTopCorner", ToString(config.actions.rightTopCorner)));
    }

    return config;
}

}  // namespace edge
