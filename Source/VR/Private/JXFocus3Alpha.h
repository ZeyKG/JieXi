#pragma once

#include "CoreMinimal.h"

struct FJXReturnPortalAperture
{
    FVector Center;
    FVector Along;
    FVector Across;
    FVector Normal;
};

namespace JXFocus3Alpha
{
    void Register();
    void Unregister();
    void SetEnabled(bool bEnabled);
    void SetCameraRequest(bool bShowHub, TOptional<FJXReturnPortalAperture> Aperture);
    bool ConsumeCameraFrame_RHIThread(int64 DisplayTime);
}
