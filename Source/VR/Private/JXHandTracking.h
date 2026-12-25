#pragma once

#include "CoreMinimal.h"

class UObject;
enum class EControllerHand : uint8;

namespace JXHandTracking
{
    struct FSample
    {
        TArray<FVector> JointLocations;
        TArray<float> JointRadii;
        FQuat PalmRotation = FQuat::Identity;
        FVector PalmLocation = FVector::ZeroVector;
        FVector PinchLocation = FVector::ZeroVector;
        double PinchDistanceCm = TNumericLimits<double>::Max();
    };

    /** Read live OpenXR joints in the pawn's tracking origin. Call on the game thread. */
    bool Sample(UObject* Context, EControllerHand Hand, const FTransform& TrackingOriginToWorld, FSample& Out);

    /** Separate close/open thresholds prevent tracking noise from dropping held objects. */
    bool IsPinching(const FSample& Sample, bool bPreviouslyPinching);
}
