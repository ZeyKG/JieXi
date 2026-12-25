#pragma once
#include "ProceduralMeshComponent.h"

namespace JXPalmLight
{
// Local centimetres, X along the hand, Z toward the back of the hand.
// One section per hand. A change of element rebuilds it, motion only changes its transform.
inline void Build(UProceduralMeshComponent& Mesh,int32 Kind)
{
    const FColor Tints[]={FColor(30,210,255),FColor(109,78,255),FColor(255,49,4),FColor(0,191,146)};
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
            const double Width=FMath::Sin(UE_PI*T)*(Band==2?.54:(Kind==0 || Kind==3?1.56:1.12));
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
    // Alpha-bearing ribbons remain legible on bright passthrough. Add them
    // to the existing section once. UV phase supplies motion without ticking
    // a particle system or drawing another full-screen layer.
    if(Kind>=0 && Kind<=2)
    {
        const int Strands=Kind==2?7:Kind==1?5:3;
        const int Steps=Kind==2?7:Kind==1?12:22;
        for(int S=0;S<Strands;++S)
        {
            const double Phase=2.*UE_PI*S/Strands;
            for(int K=0;K<=Steps;++K)
            {
                const double T=double(K)/Steps;
                const double Bell=FMath::Sin(UE_PI*T);
                double Angle=Phase, Radius=5., X=0., Half=0.;
                FColor Color=Tints[Kind];
                if(Kind==0)
                {
                    // Broad wind trails spiral from the cuff past the knuckles.
                    X=-4.+17.*T;
                    Angle+=5.9*T;
                    Radius=3.6+2.6*Bell+1.2*T;
                    Half=1.28*Bell;
                }
                else if(Kind==1)
                {
                    // Stepped lightning with bright alternating junctions.
                    X=-5.+18.*T;
                    Angle+=1.9*T+.23*FMath::Sin(9.7*K+S);
                    Radius=4.4+1.45*Bell+.55*FMath::Cos(K*4.2+S);
                    Half=(S%2?.40:.64)*(.18+.82*Bell);
                    if((K+S)%3==1)Color=FColor(124,208,255);
                }
                else
                {
                    // Taper the orange tips away from the controls.
                    X=11.-(9.+3.*FMath::Cos(4.*S))*T;
                    Angle+=.24*FMath::Sin(7.*T+S);
                    Radius=3.5+3.5*T;
                    Half=1.24*Bell*(1.26-T);
                    Color=FColor(255,uint8(148.-123.*T),8);
                }
                const FVector P(X,Radius*FMath::Sin(Angle),Radius*.83*FMath::Cos(Angle));
                const FVector W(0.,Half*FMath::Cos(Angle),-Half*FMath::Sin(Angle));
                const int J=Points.Num();
                for(int Sign:{-1,1})
                {
                    Points.Add(P+W*Sign);
                    UV.Emplace(T+.31*S,Sign*(Kind==1?.72:.98));
                    Colors.Add(Color);
                }
                if(K)Faces.Append({J-2,J-1,J,J,J-1,J+1});
            }
        }
    }
    Mesh.CreateMeshSection(0,Points,Faces,{},UV,Colors,{},false);
}
}
