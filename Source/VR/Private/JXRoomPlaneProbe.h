#pragma once

#if PLATFORM_WINDOWS || PLATFORM_ANDROID
#include "OpenXRCore.h"

namespace JXRoomPlaneProbe
{
    // Call after XR_EXT_plane_detection has been enabled for this instance.
    void LogCapabilities(XrInstance Instance, XrSystemId System);
}
#endif
