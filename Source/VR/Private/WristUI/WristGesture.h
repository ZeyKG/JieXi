#pragma once
#include "CoreMinimal.h"

namespace JXWristDial
{
// The opening has OpenXR joints but no animated forearm. SK_JXArm extends
// toward the elbow along local -Y and is mirrored on the left.
inline FTransform LeftForearm(const FTransform& Hand)
{
    const auto Basis=FRotationMatrix::MakeFromYZ(Hand.GetUnitAxis(EAxis::X),Hand.GetUnitAxis(EAxis::Z));
    return FTransform(Basis.ToQuat(),Hand.GetLocation(),FVector(-1,1,1));
}
}

// Only an approaching live index can press it. Require withdrawal before rearming.
struct FWristGesture
{
    double LastDialTime=-1000;
    bool Near=false, Locked=true;

    bool Update(double Now,bool Left,bool Front,bool Right,double Distance,float Radius,bool Enabled)
    {
        if(Left)LastDialTime=Front?Now:-1000;
        const bool Valid=Left&&Front&&Right;
        const double Contact=FMath::Min(2.1,double(Radius));
        Near=Valid&&Distance<Contact+3.;
        if(!Valid || !Enabled){Locked=true;return false;}
        if(Distance>Contact+1.8)Locked=false;
        if(Locked || Distance>Contact)return false;
        Locked=true;
        return true;
    }
};
