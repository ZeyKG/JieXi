#pragma once
#if PLATFORM_ANDROID && !UE_BUILD_SHIPPING
class UWorld;
namespace JXCityProbe
{
    // Called on the game thread, never from a render command.
    bool SuppressWater(const UWorld* World);
    bool SuppressCarParticles(const UWorld* World);
}
#endif
