#pragma once
#include "ProceduralMeshComponent.h"

namespace JXPalmLight
{
// Local centimetres, X along the hand, Z toward the back of the hand.
// One section per hand. A change of element rebuilds it, motion only changes its transform.
inline void Build(UProceduralMeshComponent& Mesh,int32 Kind)
{
    const FColor Tints[]={FColor(52,185,255),FColor(99,110,255),FColor(255,59,6),FColor(0,191,146)};
    TArray<FVector> Points;
    TArray<FVector2D> UV;
    TArray<FColor> Colors;
    TArray<int32> Faces;
    constexpr int N=14;
    for(int Band=0;Band<3;++Band)
    {
        const double Side=Band==0?-1.:1.;
        const FColor Tint=Band==2 ? FColor(255,255,255) : Tints[Kind];
        for(int I=0;I<=N;++I)
        {
            const double T=double(I)/N;
            const double Bell=FMath::Sin(UE_DOUBLE_PI*T);
            double A=Side*(1.1-1.56*T+.25*Bell);
            double X=.2+10.6*T-1.4*Band;
            if (Kind==1) A+=Bell*(I%2?.12:-.12);
            if (Kind==2) { X-=2.*(1.-T); A+=.20*FMath::Sin(9.*T+Band); }
            if (Kind==3) A+=.26*FMath::Sin(6.*T+Band*.6);
            if (Band==2) { A=-1.66+2.92*T; X=6.7+1.3*Bell; }
            const double R=3.12+1.44*FMath::SmoothStep(0.,.76,T)+(Band==2?1.:0.);
            const double Width=Bell*(Band==2?.54:(Kind==0 || Kind==3?1.56:1.12));
            const FVector C(X,R*FMath::Sin(A),R*.65*FMath::Cos(A));
            const FVector Across=Band==2 ? FVector::ForwardVector : FVector(0.,FMath::Cos(A),-FMath::Sin(A));
            const int32 J=Points.Num();
            for(int Sign : {-1,1})
            {
                Points.Add(C+Across*(Sign*Width));
                UV.Add(FVector2D(T+Band*.38,Sign));
                Colors.Add(Tint);
            }
            if(I) Faces.Append({J-2,J-1,J,J,J-1,J+1});
        }
    }
    Mesh.CreateMeshSection(0,Points,Faces,{},UV,Colors,{},false);
}
}
