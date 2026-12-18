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
}
