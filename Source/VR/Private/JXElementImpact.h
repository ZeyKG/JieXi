#pragma once

#include "CoreMinimal.h"

// Shared contact clock. Travel, hand effects and guard responses are independent.
namespace JXElementImpact
{
    inline constexpr float Duration = .46f;

    inline float Weight(float Age)
    {
        return 1.f - FMath::SmoothStep(Duration * .50f, Duration, Age);
    }
}
