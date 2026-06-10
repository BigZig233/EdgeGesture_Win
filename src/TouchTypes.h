#pragma once

#include <cstdint>
#include <vector>

namespace edge {

struct TouchContact {
    std::uint32_t id = 0;
    double x = 0.0;
    double y = 0.0;
    bool tipDown = false;
};

struct TouchFrame {
    std::uintptr_t deviceId = 0;
    std::uint64_t timestampMs = 0;
    std::vector<TouchContact> contacts;
    std::uint32_t reportedContactCount = 0;
};

enum class Region {
    Other,
    LeftEdge,
    RightEdge,
    LeftTopCorner,
    RightTopCorner,
};

enum class ActionType {
    None,
    Brightness,
    Volume,
    CtrlF12,
    EdgeCtrlW,
};

enum class MouseButton {
    Left,
    Right,
    Middle,
};

const char* ToString(Region region);
const char* ToString(ActionType action);
const char* ToString(MouseButton button);

}  // namespace edge
