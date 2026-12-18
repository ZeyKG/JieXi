#pragma once

#include "CoreMinimal.h"
#include "HeadMountedDisplayTypes.h"

// The room's alpha-holdout material reveals the system passthrough underneath
// virtual scenery. Use live joints only, never the recording skeleton or camera pixels.
namespace JXHandWindow
{
inline bool Build(const TArray<FVector>& Joints, double Units, TArray<FVector>& Vertices, TArray<int32>* Triangles)
{
    if (Joints.Num()!=EHandKeypointCount || !(Units>0.)) return false;
    const FVector Wrist=Joints[int32(EHandKeypoint::Wrist)];
    for (const FVector& P:Joints)
        if (P.ContainsNaN() || FVector::DistSquared(P,Wrist)>FMath::Square(30.*Units)) return false;
    const int32 Index=int32(EHandKeypoint::IndexProximal);
    const int32 Little=int32(EHandKeypoint::LittleProximal);
    const double Width=FVector::Distance(Joints[Index],Joints[Little])/Units;
    if (Width<2. || Width>13.) return false;
    const double Cm=FMath::Clamp(Width/5.6,.78,1.18)*Units;
    constexpr int32 Sides=6;
    Vertices.Reset(20*2*Sides);
    if (Triangles) Triangles->Reset(20*Sides*6);
    const auto Segment=[&](FVector A,FVector B,double Radius)
    {
        const int32 Base=Vertices.Num();
        const FVector Axis=(B-A).GetSafeNormal(UE_SMALL_NUMBER,FVector::ForwardVector);
        FVector X,Y;
        Axis.FindBestAxisVectors(X,Y);
        const double R=Radius*Cm;
        A-=Wrist+Axis*(.52*R);
        B-=Wrist-Axis*(.52*R);
        constexpr double C[Sides]={1.,.5,-.5,-1.,-.5,.5};
        constexpr double S[Sides]={0.,.866,.866,0.,-.866,-.866};
        for(int32 I=0; I<Sides; ++I)
        {
            const FVector V=(X*C[I]+Y*S[I])*R;
            Vertices.Add(A+V);
            Vertices.Add(B+V);
            if (Triangles)
            {
                const int32 L=Base+I*2, N=Base+((I+1)%Sides)*2;
                Triangles->Append({L,L+1,N,N,L+1,N+1});
                if(I>0 && I<Sides-1) Triangles->Append({Base,L,N,Base+1,N+1,L+1});
            }
        }
    };
    for (int32 Base : {int32(EHandKeypoint::ThumbMetacarpal),Index,
        int32(EHandKeypoint::MiddleProximal),int32(EHandKeypoint::RingProximal),Little})
    {
        if(Base!=int32(EHandKeypoint::ThumbMetacarpal))
            Segment(FMath::Lerp(Wrist,Joints[Base-1],.65),Joints[Base],1.35);
        for(int32 K=0; K<3; ++K)
            Segment(Joints[Base+K],Joints[Base+K+1],(Base<Index?1.10:.94)-K*.08);
    }
    Segment(Wrist,Joints[int32(EHandKeypoint::Palm)],1.84);
    return true;
}
}
