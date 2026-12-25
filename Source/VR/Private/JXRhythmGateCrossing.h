#pragma once

#include "CoreMinimal.h"

enum class EJXRhythmGateCrossing : uint8
{
    None,
    EnterWorld,
    ExitWorld
};

struct FJXRhythmGateOpening
{
    /** Local X is normal to the gate. Local Y and Z follow its visual aperture. Scale is ignored. */
    FTransform Plane = FTransform::Identity;
    FVector2D HalfSizeCm{90., 120.};
    FVector2D BodyClearanceCm{16., 8.};
    double ThresholdCm = 8.;
    double MaxStepCm = 75.;
};

/** Tracks one fixed gate using consecutive samples of a world-space body point. */
class FJXRhythmGateCrossing
{
public:
    /** Either physical direction can change the layer. bInside identifies the layer before this sample. */
    EJXRhythmGateCrossing Sample(const FJXRhythmGateOpening& Opening, const FVector& BodyPosition,
        bool bInside, bool bTracked = true);

    /** Discards the path when tracking is interrupted or the gate is moved. */
    void Reset();

private:
    FVector PreviousBody = FVector::ZeroVector;
    int32 ArmedSide = 0;
    bool bHasPrevious = false;
};
