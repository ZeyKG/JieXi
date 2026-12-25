#pragma once
#include "CoreMinimal.h"
#include "../JXXRInteraction.h"

namespace JXDeckGrip
{
inline constexpr double XRPageScale=1.20;
inline constexpr double CardScale=1.12;
inline constexpr double BackScale=1.36;

// A tilted card can put its far edge beyond arm's length. Extend the
// pinch window only along the ray hitting that part of the card. Measure
// from the fixed rack origin so leaning away does not extend the reach.
inline bool CanPinch(double Offset,double PointRange,double RackDepth)
{
    const double Extra=FMath::Max(0.,PointRange-RackDepth);
    return Offset>=-JXXRInteraction::CardDepth && Offset<=JXXRInteraction::CardDepth+.75*Extra;
}

// Each hand must first be seen open. A second hand can hover without
// supplying a pinch for the hand already holding the card.
struct FHand
{
    bool Ready=false, Down=false, Pressed=false;
    int32 Last=INDEX_NONE;
    FVector Contact=FVector::ZeroVector;
    float Age=1.f;
    void Step(bool Valid, double Gap, bool Holding, float Dt)
    {
        if(!Valid || !FMath::IsFinite(Gap) || Gap<0.)
        {
            *this=FHand{};
            return;
        }
        Age+=Dt;
        Down=Gap<=(Holding?5.3:3.5);
        Pressed=Ready && Down;
        if(Down)Ready=false;
        else if(Gap>4.6)Ready=true;
    }
    void Hover(int32 Index, FVector Grip)
    {
        Last=Index;
        Contact=Grip;
        Age=0.f;
    }
};
struct FChoice
{
    int32 Side=INDEX_NONE, Card=INDEX_NONE;
    FVector Point=FVector::ZeroVector;
    bool Pressed=false;
    double Score=DBL_MAX;
    void Offer(int32 Hand,int32 Slot,FVector At,double Distance,bool Edge)
    {
        if(Edge!=Pressed ? !Edge : Distance>=Score)return;
        Side=Hand; Card=Slot; Point=At; Pressed=Edge; Score=Distance;
    }
};
inline int32 Other(int32 Side){return 1-Side;}
inline FTransform Carry(const FTransform& Original,const FQuat& Rotation,const FVector& Pinch,const FVector& Contact)
{
    return FTransform(Rotation,Pinch-Rotation.RotateVector(Contact*Original.GetScale3D()),Original.GetScale3D());
}
}
