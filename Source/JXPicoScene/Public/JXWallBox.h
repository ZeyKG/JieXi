#pragma once

#include "CoreMinimal.h"

namespace JXWallBox
{
// PICO wall bounds are a center and full dimensions in the local YZ plane.
inline TArray<FVector> Corners(const FVector& Center, double Width, double Height)
{
    const FVector Y(0., Width * .5, 0.);
    const FVector Z(0., 0., Height * .5);
    return {Center - Y - Z, Center + Y - Z, Center + Y + Z, Center - Y + Z};
}
}
