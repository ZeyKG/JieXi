#include "JXHandTracking.h"

#include "Engine/Engine.h"
#include "HeadMountedDisplayTypes.h"
#include "IXRTrackingSystem.h"

bool JXHandTracking::Sample(UObject* Context, EControllerHand Hand, const FTransform& TrackingOriginToWorld, FSample& Out)
{
    Out.JointLocations.Reset();
    Out.JointRadii.Reset();
    Out.PinchDistanceCm = TNumericLimits<double>::Max();

    IXRTrackingSystem* XR = GEngine ? GEngine->XRSystem.Get() : nullptr;
    if (!XR || XR->GetSystemName() != FName(TEXT("OpenXR"))) return false;

    FXRHandTrackingState State;
    XR->GetHandTrackingState(Context, EXRSpaceType::UnrealWorldSpace, Hand, State);
    if (!State.bValid || State.TrackingStatus != ETrackingStatus::Tracked ||
        State.HandKeyLocations.Num() != EHandKeypointCount ||
        State.HandKeyRotations.Num() != EHandKeypointCount)
    {
        return false;
    }

    constexpr int32 Palm = static_cast<int32>(EHandKeypoint::Palm);
    constexpr int32 Thumb = static_cast<int32>(EHandKeypoint::ThumbTip);
    constexpr int32 Index = static_cast<int32>(EHandKeypoint::IndexTip);
    const FVector& PalmLocation = State.HandKeyLocations[Palm];
    const FVector& IndexLocation = State.HandKeyLocations[Index];
    const FVector& ThumbLocation = State.HandKeyLocations[Thumb];
    const double WorldToMeters = XR->GetWorldToMetersScale();
    if (!FMath::IsFinite(WorldToMeters) || WorldToMeters <= UE_SMALL_NUMBER ||
        PalmLocation.ContainsNaN() || IndexLocation.ContainsNaN() || ThumbLocation.ContainsNaN())
    {
        return false;
    }
    const double IndexFromPalm = FVector::Dist(IndexLocation, PalmLocation) / WorldToMeters;
    const double ThumbFromPalm = FVector::Dist(ThumbLocation, PalmLocation) / WorldToMeters;
    if (IndexFromPalm < .003 || IndexFromPalm > .3 || ThumbFromPalm < .003 || ThumbFromPalm > .3)
    {
        return false;
    }

    // UE's OpenXR Hand Tracking implementation returns world joint transforms.
    // Convert through the current runtime origin so the sample matches the pawn's calibrated pose.
    const FTransform RuntimeToWorld = XR->GetTrackingToWorldTransform();
    Out.JointLocations.Reserve(EHandKeypointCount);
    for (const FVector& JointLocation : State.HandKeyLocations)
    {
        const FVector TrackingLocation = RuntimeToWorld.InverseTransformPosition(JointLocation);
        Out.JointLocations.Add(TrackingOriginToWorld.TransformPosition(TrackingLocation));
    }
    Out.JointRadii=MoveTemp(State.HandKeyRadii); // OpenXR already applies WorldToMeters.
    const FQuat& PalmRotation = State.HandKeyRotations[Palm];
    Out.PalmRotation = !PalmRotation.ContainsNaN() && PalmRotation.IsNormalized()
        ? TrackingOriginToWorld.TransformRotation(RuntimeToWorld.InverseTransformRotation(PalmRotation))
        : TrackingOriginToWorld.GetRotation();
    Out.PalmLocation = Out.JointLocations[Palm];
    Out.PinchLocation = (Out.JointLocations[Thumb] + Out.JointLocations[Index]) * .5;
    Out.PinchDistanceCm = FVector::Dist(IndexLocation, ThumbLocation) * (100.0 / WorldToMeters);
    return true;
}

bool JXHandTracking::IsPinching(const FSample& Sample, bool bPreviouslyPinching)
{
    constexpr double PinchCloseCm = 2.4;
    constexpr double PinchOpenCm = 3.5;
    return Sample.PinchDistanceCm <= (bPreviouslyPinching ? PinchOpenCm : PinchCloseCm);
}
