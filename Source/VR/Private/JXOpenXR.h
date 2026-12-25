#pragma once

#include "CoreMinimal.h"

class AJXPortal;

namespace JXOpenXR
{
    void Register();
    void Unregister();
    bool IsHeadsetAvailable();
    bool HasPassthrough();
    /** Show the hub camera, one live return aperture, or neither. Call on the game thread. */
    void ShowPassthrough(bool bShowHub, const AJXPortal* ReturnPortal = nullptr);
    uint32 GetRoomOriginRevision();

    // UE transform composition is left-to-right. OpenXR describes the NEW
    // natural origin in OLD space, excluding our application offset.
    inline FTransform RebaseRoom(const FTransform& Base, const FTransform& NewInOld)
    {
        FTransform Result=Base*NewInOld.Inverse();
        Result.NormalizeRotation();
        return Result;
    }
#if WITH_JX_PICO_ROOM_SCENE
    void BeginWorldLock();
    void UpdateWorldLock();
#endif
}
