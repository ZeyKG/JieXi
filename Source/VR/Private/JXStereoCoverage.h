#pragma once

#include "CoreMinimal.h"

class IStereoRendering;
class IXRTrackingSystem;

namespace JXStereoCoverage
{
    bool GetQuad(IStereoRendering& Device, IXRTrackingSystem* Tracking,
        double Distance, FVector2D& Size, FVector& Center);

    inline FVector2D CinemaSize(double Distance)
    {
        // 68 degrees horizontally, 37 vertically. Keep all four edges in view.
        return FVector2D(1.35*Distance,.675*Distance);
    }
}

