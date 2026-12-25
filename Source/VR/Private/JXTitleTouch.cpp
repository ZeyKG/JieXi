#include "JXTitleTouch.h"
#include "JXHandTracking.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HeadMountedDisplayTypes.h"
#include "IXRTrackingSystem.h"

bool FJXTitleTouch::FFinger::Sample(const FVector& TipCm, float Dt, bool bReady)
{
    if (TipCm.ContainsNaN())
    {
        *this = {};
        return false;
    }
    const FVector Previous = Position;
    const bool bContinuous = bValid && Dt >= 0.f && Dt <= .12f &&
        FVector::DistSquared(Previous, TipCm) <= FMath::Square(18.);
    Position = TipCm;
    bValid = true;
    if (!bReady || !bContinuous) bArmed = false;

    // Require a tracked approach. A hand first detected inside the button
    // must withdraw and touch again. Sweep the plane to catch fast taps.
    if (bReady && bArmed && Previous.X < ContactX && TipCm.X >= ContactX)
    {
        bArmed = false;
        const double T = (ContactX - Previous.X) / (TipCm.X - Previous.X);
        const FVector Hit = FMath::Lerp(Previous, TipCm, T);
        return FMath::Abs(Hit.Y) <= HalfWidthCm && FMath::Abs(Hit.Z) <= HalfHeightCm;
    }
    if (bReady && TipCm.X <= -4.) bArmed = true;
    return false;
}

bool FJXTitleTouch::Update(UObject* Context, float Age, float Dt)
{
    IXRTrackingSystem* XR = GEngine ? GEngine->XRSystem.Get() : nullptr;
    const double Scale = XR ? XR->GetWorldToMetersScale() * .01 : 0.;
    FQuat Head;
    FVector Eye;
    if (!XR || !FMath::IsFinite(Scale) || Scale <= UE_SMALL_NUMBER ||
        !XR->IsHeadTrackingAllowedForWorld(*Context->GetWorld()) ||
        !XR->IsTracking(IXRTrackingSystem::HMDDeviceId) ||
        !XR->GetCurrentPose(IXRTrackingSystem::HMDDeviceId, Head, Eye) ||
        Eye.ContainsNaN() || Head.ContainsNaN() || !Head.IsNormalized())
    {
        *this = {};
        return false;
    }

    // Lock to the starting pose, not the player's gaze. Re-establish the
    // board after a recenter or a large translation out of reach.
    const FVector Offset = Board.InverseTransformPositionNoScale(Eye) / UnitsPerCm;
    if (!bLocated || !FMath::IsNearlyEqual(UnitsPerCm, Scale) ||
        (Offset + FVector(DistanceCm, 0., 0.)).SizeSquared() > FMath::Square(32.))
    {
        *this = {};
        UnitsPerCm = Scale;
        const FQuat Yaw = FRotator(0., Head.Rotator().Yaw, 0.).Quaternion();
        Board = FTransform(Yaw, Eye + Yaw.GetForwardVector() * DistanceCm * Scale);
        bLocated = true;
    }

    const bool bReady = bPresented && Age >= ReadyAt && !bConsumed;
    bPresented = false; // Draw must confirm a live stereo layer again each frame.
    for (int32 I = 0; I < 2; ++I)
    {
        JXHandTracking::FSample Hand;
        const EControllerHand Side = I == 0 ? EControllerHand::Left : EControllerHand::Right;
        if (!JXHandTracking::Sample(Context, Side, FTransform::Identity, Hand))
        {
            Fingers[I] = {};
            continue;
        }
        const FVector Tip = Hand.JointLocations[static_cast<int32>(EHandKeypoint::IndexTip)];
        if (Fingers[I].Sample(LocalTip(Tip), Dt, bReady))
        {
            bConsumed = true;
            UE_LOG(LogTemp, Display, TEXT("JX_TITLE_TOUCH hand=%s"), I == 0 ? TEXT("left") : TEXT("right"));
            return true;
        }
    }
    return false;
}
