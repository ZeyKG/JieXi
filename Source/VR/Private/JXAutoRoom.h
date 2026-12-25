#pragma once
#include "JXRoundFront.h"

namespace JXAutoRoom
{
inline bool IsSpacePro(const FString& Device)
{
    return Device.Contains(TEXT("swan")) || Device.Contains(TEXT("Space Pro")) ||
        Device.Contains(TEXT("SpacePro"));
}

// Only a positively identified Ultra running the independent trial may
// play without a measured surface. Never infer a headset from API failures.
inline bool AllowsTestSurface(const FString& Package,const FString& Model,
    const FString& Product,const FString& Headset)
{
    if(Package!=TEXT("com.betweenworlds.jiexi.trial") || IsSpacePro(Model) ||
        IsSpacePro(Product) || IsSpacePro(Headset))return false;
    return Model.Equals(TEXT("A9210"),ESearchCase::IgnoreCase) ||
        Product.Equals(TEXT("sparrow"),ESearchCase::IgnoreCase) ||
        Model.Equals(TEXT("PICO 4 Ultra"),ESearchCase::IgnoreCase) ||
        Headset.Equals(TEXT("PICO 4 Ultra"),ESearchCase::IgnoreCase);
}

inline bool CoversFront(const JXRoundFront::FHit& Hit)
{
    return Hit.Distance>0. && Hit.OffAxis<=.01;
}

inline bool TestSurface(const FVector& Eye,const FVector& Heading,double Floor,
    bool Allowed,TArray<JXRoundFront::FWallPlane>& Planes,JXRoundFront::FHit& Hit)
{
    if(!Allowed || CoversFront(Hit))return false;
    // Same room scale and breakable surface as the UE preview, aligned to
    // the initial dial. Do not combine it with unrelated side/rear planes.
    const FVector Axis=Heading.GetSafeNormal2D();
    if(Axis.IsNearlyZero() || !FMath::IsFinite(Floor))return false;
    const double Height=FMath::Max(262.,Eye.Z-Floor+55.);
    const FVector Mid=FVector(Eye.X,Eye.Y,Floor+Height*.5)+Axis*235.;
    const FVector Along=FVector::UpVector^Axis;
    JXRoundFront::FHit Test;
    Test.Consider(Eye,Axis,Mid,Along,456.,Height);
    if(!CoversFront(Test))return false;
    Planes.Reset();
    Planes.Add(JXRoundFront::FWallPlane{Mid,Along,456.,Height});
    Hit=Test;
    return true;
}
}
