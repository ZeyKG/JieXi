#pragma once
#include "CoreMinimal.h"

// Only the visible radius changes. Hit testing keeps the competition grip area.
namespace JXRiftAim
{
    inline double CoreScale(float Power)
    {
        return FMath::Lerp(.70, 1., double(Power));
    }
    inline double GateScale(float Fraction)
    {
        return 1. + .16*FMath::SmoothStep(0.f,1.f,Fraction);
    }
}
