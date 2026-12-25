#pragma once
#include "CoreMinimal.h"

namespace JXArmProjection
{
// Only the emblem drives translation. Palm roll and the IK elbow pole never
// drive the page orientation. Keep the lower edge clear of the wrist.
inline FTransform Solve(const FVector& Dial, const FTransform& View, const FVector& OpenForward,
                        const FVector& Previous,
                        const FVector& PreviousCenter, double Dt, double Width, bool Tracked)
{
    const FVector Eye=View.GetLocation();
    const FVector Up=FVector::UpVector;
    const FVector Ahead=OpenForward.GetSafeNormal2D(UE_SMALL_NUMBER,FVector::ForwardVector);
    const FVector Right=Up^Ahead;
    const double Lift=Width*.28125+(Tracked?10.:4.);
    FVector Center=Dial+Ahead*(Tracked?19.:24.)+Right*(Width*(Tracked?.155:.11))+Up*Lift;
    const bool Smooth=Dt>0. && !Previous.IsNearlyZero() && FVector::DistSquared(Center,PreviousCenter)<1600.;
    if(Smooth)
    {
        const double D=FVector::Dist(Center,PreviousCenter);
        const double Rate=10.+16.*FMath::SmoothStep(.5,7.,D);
        Center=FMath::Lerp(PreviousCenter,Center,1.-FMath::Exp(-Rate*Dt));
    }
    FVector Normal=(Eye-Center).GetSafeNormal(UE_SMALL_NUMBER,-Ahead);
    if(Smooth && (Previous|Normal)>.5)
        Normal=FMath::Lerp(Previous,Normal,1.-FMath::Exp(-12.*Dt)).GetSafeNormal();
    const FVector PageUp=FMath::Abs(Normal.Z)<.98?Up:FVector::CrossProduct(Normal,Right);
    return FTransform(FRotationMatrix::MakeFromXZ(Normal,PageUp).ToQuat(),Center,FVector(Width/1920.));
}
}
