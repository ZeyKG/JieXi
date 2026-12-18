#pragma once

#include "ArmSurface.h"

// Moving contour in local space around the wrist socket that accepts a card.
namespace JXImprintFlow
{
using V=FVector;
using C=FLinearColor;
constexpr float Duration=1.24f;
constexpr double Tau=2.*UE_DOUBLE_PI;

struct FPalette
{
    C Shade;
    C Light;
};

inline FPalette Palette(int32 Index)
{
    // M_Phosphor multiplies vertex colours by five. Reserve the brighter
    // values for the travelling highlight, especially on the saturated red.
    using WristArt::Hex;
    switch(Index)
    {
    case 1:return {Hex(0x4E3459)*.27f,Hex(0x9F8DEF)*.22f};
    case 2:return {Hex(0x420404)*.52f,Hex(0x420404)*6.f};
    case 3:return {Hex(0x3A5874)*.25f,Hex(0xAFCEFD)*.21f};
    default:return {C::White*.27f,C::White*.83f};
    }
}

inline void Draw(UProceduralMeshComponent& Mesh,double Time,float Age,int32 From,int32 To,bool Ready,bool Deck=false)
{
    // Only the wrist contour expands. The card target stays at the same
    // position and keeps its original hit radius throughout the animation.
    const float Pulse=FMath::SmoothStep(0.f,.50f,Age)*(1.f-FMath::SmoothStep(.50f,1.12f,Age));
    const double Scale=(Deck?1.34:1.)*(1.+.18*Pulse);
    const FPalette Start=Palette(From),End=Palette(To);
    const float Mix=FMath::SmoothStep(0.f,.86f,Age);
    const C Dark=FMath::Lerp(Start.Shade,End.Shade,Mix);
    const C Bright=FMath::Lerp(Start.Light,End.Light,Mix);
    auto Map=[](V Offset){return JXArmSurface::Ring(Offset.X,Offset.Y)-JXArmSurface::Ring();};

    constexpr int RingSteps=84,Vertices=2*(RingSteps+1);
    const FProcMeshSection* Current=Mesh.GetProcMeshSection(0);
    const bool Create=!Current||Current->ProcVertexBuffer.Num()!=Vertices;
    TArray<V> Points;
    TArray<FColor> Colors;
    TArray<int32> Indices;
    Points.Reserve(Vertices);
    Colors.Reserve(Vertices);
    if(Create)Indices.Reserve(6*RingSteps);

    // Use the idle loop at every scale to avoid a shape change on insertion.
    V Loop[RingSteps];
    for(int I=0;I<RingSteps;++I)
    {
        const double A=Tau*I/RingSteps;
        const double Wave=.094*cos(3*A-1.1*Time)+.058*sin(2*A+.81*Time)+.036*cos(4*A+.63*Time);
        Loop[I]=WristArt::Rad(A)*(1.54*(1.+Wave)*Scale);
    }
    for(int I=0;I<=RingSteps;++I)
    {
        const double A=Tau*I/RingSteps;
        const double Crest=.5+.5*cos(3*A-2.16*Time+.94*sin(A+Time));
        const double Width=(.075+.29*Crest*Crest)*Scale;
        const V Tangent=Loop[(I+1)%RingSteps]-Loop[(I+RingSteps-1)%RingSteps];
        const V E=(Tangent^V::UpVector).GetSafeNormal()*(Width*.5);
        const V Center=Loop[I%RingSteps];
        Points.Add(Map(Center-E));
        Points.Add(Map(Center+E));
        const float Light=Ready?1.f:float(.76+.24*sin(2*A-2.45*Time));
        Colors.Add(FMath::Lerp(Dark,Bright,Light*.5f).ToFColor(false));
        Colors.Add(FMath::Lerp(Dark,Bright,Light).ToFColor(false));
        if(Create&&I>0)
        {
            const int K=I*2;
            Indices.Append({K-2,K-1,K,K,K-1,K+1});
        }
    }
    if(Create)Mesh.CreateMeshSection(0,Points,Indices,{},{},Colors,{},false);
    else Mesh.UpdateMeshSection(0,Points,{},{},Colors,{});
}
}
