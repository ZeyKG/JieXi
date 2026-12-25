#pragma once
#include "CoreMinimal.h"

namespace JXRoundFront
{
struct FWallPlane
{
    FVector Center;
    FVector Along;
    double Width;
    double Height;
    bool Live=false;
};

struct FHit
{
    FVector Forward=FVector::ZeroVector;
    FVector Center=FVector::ZeroVector;
    double Depth=0., Distance=0., Width=0., Height=0., OffAxis=180.;
    bool Live=false;

    // In the horizontal cross section a wall is a finite segment. Rank by
    // the smallest angle to a point on that segment, then by range. Never
    // select a wall through the player, a floor, or the infinite extension
    // of a wall at the other end of a corridor.
    const TCHAR* Consider(FVector Eye,FVector Ray,FVector Mid,FVector Along,double W,double H,bool Dynamic=false)
    {
        if(Eye.ContainsNaN() || Ray.ContainsNaN() || Mid.ContainsNaN() || Along.ContainsNaN() ||
            !FMath::IsFinite(W) || !FMath::IsFinite(H) || W<80. || W>3000. || H<100. || H>650. ||
            FMath::Abs(Along.Z)>.18 || Along.IsNearlyZero())return TEXT("geometry");
        if(FMath::Abs(Eye.Z-Mid.Z)>H*.5+3.)return TEXT("height");
        Ray=Ray.GetSafeNormal2D();
        Along=Along.GetSafeNormal2D();
        FVector Normal=Along^FVector::UpVector;
        if(((Mid-Eye)|Normal)<0.)Normal=-Normal;
        const double Incidence=Ray|Normal;
        if(Incidence<.42261826)return TEXT("side_or_behind");
        const double D=(Mid-Eye)|Normal;
        if(D<20. || D>1500.)return TEXT("range");
        const double Offset=(Eye-Mid)|Along;
        // The passthrough mask must enclose the eye. Reject slivers that
        // are entirely beside the player, including a wall across a doorway.
        if(FMath::Abs(Offset)>=W*.5-2.)return TEXT("beyond_edge");
        const double OnLine=Offset+D*(Ray|Along)/Incidence;
        const double End=FMath::Clamp(OnLine,-W*.5,W*.5);
        const FVector Closest=Normal*D+Along*(End-Offset);
        const double Angle=FMath::Abs(OnLine)<=W*.5+.01 ? 0. :
            FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Ray|Closest.GetSafeNormal(),-1.,1.)));
        if(Angle>22.)return TEXT("outside_cone");
        const double T=Closest.Size();
        if(Angle>OffAxis+.001 || (FMath::Abs(Angle-OffAxis)<=.001 && T>=Distance))
            return TEXT("farther");
        Forward=Normal;
        Center=Mid;
        Depth=D;
        Distance=T;
        OffAxis=Angle;
        Width=W;
        Height=H;
        Live=Dynamic;
        return TEXT("candidate");
    }

    // The centre of the generated front face must be exactly the measured
    // midpoint, including when only one wall is available. The rear bound
    // is just a hidden passthrough mask unless confirmed by another plane.
    FVector FloorCenter(double HalfDepth) const
    {
        return Center-Forward*HalfDepth-FVector::UpVector*(Height*.5);
    }
};

struct FRoomFit
{
    FVector Floor;
    FVector2D Half;
    double Height;
    uint8 Walls;
};

inline FRoomFit Fit(const FHit& Hit,TConstArrayView<FWallPlane> Planes,double TrackingFloor)
{
    const FVector Side=FVector::UpVector^Hit.Forward;
    double HalfDepth=Hit.Depth;
    uint8 Mask=1;
    double Best=DBL_MAX;
    for(const auto& P:Planes)
    {
        const FVector Delta=Hit.Center-P.Center;
        const double D=Delta|Hit.Forward;
        if(D<=Hit.Depth+20. || D>=Best || FMath::Abs(P.Along|Side)<.999 ||
            FMath::Abs(Delta|Side)+Hit.Width*.5>P.Width*.5+4. ||
            FMath::Abs(Delta.Z)+Hit.Height*.5>P.Height*.5+5.)continue;
        Best=D;
        HalfDepth=D*.5;
        Mask|=4;
    }
    const FVector Floor=Hit.FloorCenter(HalfDepth);
    for(const auto& P:Planes)
    {
        if(FMath::Abs(P.Along|Hit.Forward)<.999)continue;
        const FVector Delta=P.Center-Floor;
        if(FMath::Abs(FMath::Abs(Delta|Side)-Hit.Width*.5)>4. ||
            FMath::Abs(Delta|Hit.Forward)+HalfDepth>P.Width*.5+4. ||
            FMath::Abs(P.Center.Z-Hit.Center.Z)+Hit.Height*.5>P.Height*.5+5.)continue;
        Mask|=(Delta|Side)>0.?2:8;
    }
    FVector Base=Floor;
    Base.Z=TrackingFloor;
    return {Base,FVector2D(HalfDepth,Hit.Width*.5),Floor.Z+Hit.Height-TrackingFloor,Mask};
}

}
