#include "JXRoomPlaneProbe.h"

#if PLATFORM_WINDOWS || PLATFORM_ANDROID
#include "Logging/LogMacros.h"

void JXRoomPlaneProbe::LogCapabilities(XrInstance Instance, XrSystemId System)
{
    XrSystemPlaneDetectionPropertiesEXT PlaneProperties{XR_TYPE_SYSTEM_PLANE_DETECTION_PROPERTIES_EXT};
    XrSystemProperties SystemProperties{XR_TYPE_SYSTEM_PROPERTIES, &PlaneProperties};
    const XrResult Result = xrGetSystemProperties(Instance, System, &SystemProperties);
    if (XR_FAILED(Result))
    {
        UE_LOG(LogTemp, Warning, TEXT("JX room planes: xrGetSystemProperties failed, result=%d"), static_cast<int32>(Result));
        return;
    }

    const XrPlaneDetectionCapabilityFlagsEXT Flags = PlaneProperties.supportedFeatures;
    UE_LOG(LogTemp, Display,
        TEXT("JX room planes: result=%d capabilities=0x%llx planes=%d wall=%d platform=%d floor=%d"),
        static_cast<int32>(Result), static_cast<unsigned long long>(Flags),
        (Flags & XR_PLANE_DETECTION_CAPABILITY_PLANE_DETECTION_BIT_EXT) != 0,
        (Flags & XR_PLANE_DETECTION_CAPABILITY_SEMANTIC_WALL_BIT_EXT) != 0,
        (Flags & XR_PLANE_DETECTION_CAPABILITY_SEMANTIC_PLATFORM_BIT_EXT) != 0,
        (Flags & XR_PLANE_DETECTION_CAPABILITY_SEMANTIC_FLOOR_BIT_EXT) != 0);
}
#endif
