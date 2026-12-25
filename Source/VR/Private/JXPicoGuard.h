#pragma once
#include "CoreMinimal.h"
#include "HeadMountedDisplayTypes.h"

namespace JXPicoGuard
{
// Check flexion on every finger. Pinching the index while the other
// fingers are straight, pointing, and open casting poses are not fists.
inline bool Closed(const TArray<FVector>& J, FVector Axis, bool Held)
{
    if(J.Num()!=EHandKeypointCount || !Axis.IsNormalized())return false;
    using K=EHandKeypoint;
    const FVector W=J[int32(K::Wrist)];
    const double Length=(J[int32(K::MiddleProximal)]-W).Size();
    if(!FMath::IsFinite(Length)||Length<UE_SMALL_NUMBER)return false;
    constexpr K Base[]={K::IndexProximal,K::MiddleProximal,K::RingProximal,K::LittleProximal};
    constexpr K End[]={K::IndexTip,K::MiddleTip,K::RingTip,K::LittleTip};
    for(int32 I=0;I<4;++I)
    {
        const FVector Root=J[int32(Base[I])],Tip=J[int32(End[I])];
        const FVector Delta=Tip-Root;
        if(Root.ContainsNaN() || Tip.ContainsNaN() || Delta.SizeSquared()<FMath::Square(.08*Length) ||
           (Delta|Axis)>(Held?.33:.21)*Length || Delta.SizeSquared()>FMath::Square((Held?.88:.76)*Length))
            return false;
    }
    return true;
}

// Body-relative rather than head yaw, so a glance at a side target is safe.
inline bool FacingOut(FVector Left,FVector Right,FVector LBack,FVector RBack,bool Held)
{
    const FVector Mid=(Left+Right).GetSafeNormal2D();
    if(!LBack.IsNormalized() || !RBack.IsNormalized() || Mid.IsNearlyZero())return false;
    const double MinDot=Held?.48:.64;
    return (LBack|Mid)>=MinDot && (RBack|Mid)>=MinDot &&
        (LBack|Left.GetSafeNormal2D())>.24 && (RBack|Right.GetSafeNormal2D())>.24;
}
}
