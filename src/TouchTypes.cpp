#include "TouchTypes.h"

namespace edge {

const char* ToString(Region region) {
    switch (region) {
        case Region::LeftEdge: return "left-edge";
        case Region::RightEdge: return "right-edge";
        case Region::LeftTopCorner: return "left-top-corner";
        case Region::RightTopCorner: return "right-top-corner";
        default: return "other";
    }
}

const char* ToString(ActionType action) {
    switch (action) {
        case ActionType::Brightness: return "brightness";
        case ActionType::Volume: return "volume";
        case ActionType::CtrlF12: return "ctrl-f12";
        case ActionType::EdgeCtrlW: return "edge-ctrl-w";
        default: return "none";
    }
}

const char* ToString(MouseButton button) {
    switch (button) {
        case MouseButton::Left: return "left";
        case MouseButton::Right: return "right";
        case MouseButton::Middle: return "middle";
    }
    return "unknown";
}

}  // namespace edge
