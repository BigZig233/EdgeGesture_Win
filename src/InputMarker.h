#pragma once

#include <Windows.h>

namespace edge {

inline constexpr ULONG_PTR kInjectedInputMarker =
    static_cast<ULONG_PTR>(0x4544474553545552ULL);

}  // namespace edge
