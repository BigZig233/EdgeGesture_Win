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

}  // namespace edge
