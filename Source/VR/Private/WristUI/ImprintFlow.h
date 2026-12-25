#pragma once

#include "ArmSurface.h"

namespace JXImprintFlow
{
using V=FVector;
using C=FLinearColor;
constexpr float Duration=1.24f; // Existing deck interaction lockout.
constexpr float SpinStart=.11f, SpinSeconds=.87f;
constexpr double Tau=2.*UE_DOUBLE_PI;

inline C Color(int32 Id)
{
    constexpr uint32 Palette[]={0xFFF6D7,0x9753FF,0xFF4D16,0x00BEFF};
    return WristArt::Hex(Palette[FMath::Clamp(Id,0,3)]);
}

// Project both edges of every stroke onto the very same sampled SK_JXArm
// surface used by the HP diamonds and settings dial. No eye-space offsets.
inline void Draw(UProceduralMeshComponent& Mesh,float Age,int32 Id,bool Ready)
{
    constexpr int32 Steps=16, Corners=3, VerticesPerLoop=2*(Steps*Corners+1);
    const float T=FMath::Clamp((Age-SpinStart)/SpinSeconds,0.f,1.f);
    const bool Turning=T>0.f&&T<1.f;
    const int32 Loops=Turning?10:1;
    const int32 Count=VerticesPerLoop*Loops;
    const FProcMeshSection* Old=Mesh.GetProcMeshSection(0);
    const bool Create=!Old||Old->ProcVertexBuffer.Num()!=Count;
    const C Tint=Color(Id);
    const FColor Main=Tint.CopyWithNewOpacity(Ready?1.f:.96f).ToFColor(false);
    // A resting tattoo needs only the transform update as the forearm moves.
    if(!Turning&&!Create&&Old->ProcVertexBuffer[0].Color==Main)return;

    const float Fan=FMath::SmoothStep(0.f,.17f,T)*(1.f-FMath::SmoothStep(.59f,.93f,T));
    // turn360 uses cubic-bezier(.25,.08,.17,1) on each leg.
    auto Ease=[](double X)
    {
        double U=X;
        for(int32 I=0;I<5;++I)
        {
            const double Dist=U*(.75+U*(-.99+U*1.24))-X;
            U=FMath::Clamp(U-Dist/(.75+U*(-1.98+3.72*U)),0.,1.);
        }
        return U*(.24+U*(2.52-1.76*U));
    };
    const double Rotation=Tau*(T<.35f?.47222*Ease(T/.35):
        .47222+.52778*Ease((T-.35)/.65));
    // Radius stays inside the sampled [2 cm, 14 cm] lower-arm section.
    const double Base=Ready?1.70:1.46+.20*Fan;
    TArray<V> Vertices;
    TArray<FColor> Colors;
    TArray<int32> Indices;
    Vertices.Reserve(Count);Colors.Reserve(Count);
    if(Create)Indices.Reserve(Loops*6*Corners*Steps);
    const V Origin=JXArmSurface::Ring();
    for(int32 I=Loops-1;I>=0;--I)
    {
        const double Radius=Base*(1.+.092*Fan*I);
        const double Width=I==0?.15:.076-.0032*I;
        const FColor Brush=I==0?Main:Tint.CopyWithNewOpacity((1.f-.081f*I)*Fan).ToFColor(false);
        const double Angle=UE_DOUBLE_PI+Rotation-I*Fan*(Tau/54.);
        V P[3];
        for(int32 K=0;K<Corners;++K)P[K]=WristArt::Rad(Angle+K*(Tau/3.));
        // Concentric equilateral triangles give sharp, closed miter joins.
        for(int32 J=0;J<=Steps*Corners;++J)
        {
            const int32 Segment=(J/Steps)%Corners;
            const V Dir=FMath::Lerp(P[Segment],P[(Segment+1)%Corners],double(J%Steps)/Steps);
            auto Point=[&](double R){return JXArmSurface::Ring(R*Dir.X,R*Dir.Y)-Origin;};
            const int32 N=Vertices.Num();
            Vertices.Add(Point(Radius-Width));Vertices.Add(Point(Radius+Width));
            Colors.Add(Brush);Colors.Add(Brush);
            if(Create&&J>0)Indices.Append({N-2,N-1,N,N,N-1,N+1});
        }
    }
    if(Create)Mesh.CreateMeshSection(0,Vertices,Indices,{},{},Colors,{},false);
    else Mesh.UpdateMeshSection(0,Vertices,{},{},Colors,{});
}
}
