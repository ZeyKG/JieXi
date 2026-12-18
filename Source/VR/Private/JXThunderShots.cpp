#include "JXThunderGlove.h"

#include "Materials/MaterialInstanceDynamic.h"
#include "NatureArc.h"
#include "NatureArcMesh.h"

namespace
{
// Keep the T3_1 shader's first strike, weaker return and slower scattered light
// in sync with the concert clock, including across pauses.
void SetArcLight(UMaterialInstanceDynamic& Material,const FVector& Normal,
                 float Age,float Power,float Source)
{
    const float Return=FMath::Exp(-FMath::Square((Age-.084f)*39.f));
    const float Flash=Power*(FMath::Exp(-Age*24.f)+.38f*Return);
    const float Scatter=Power*1.65f*(1.f-FMath::Exp(-Age*54.f))*FMath::Exp(-Age*9.f);
    Material.SetScalarParameterValue(TEXT("ArcTime"),Age);
    Material.SetScalarParameterValue(TEXT("Flash"),Flash);
    Material.SetScalarParameterValue(TEXT("ScatteredFlash"),Scatter);
    Material.SetScalarParameterValue(TEXT("HandFlash"),Source);
    Material.SetVectorParameterValue(TEXT("HitNormal"),FLinearColor(Normal.X,Normal.Y,Normal.Z,1.f));
}
}

void FJXThunderGlove::DrawTrail(const FTrail& Shot,const FVector& Outward)
{
    using namespace NatureArc;
    auto* Mesh=Shot.Arc.Mesh.Get();
    auto* Material=Shot.Arc.Material.Get();
    if(!Mesh || !Material) return;
    // The component origin is the swept tip. Keep the frame unrotated because
    // the volume shader compares its vertex directions to the world-space eye.
    Mesh->SetWorldTransform(FTransform(Shot.Tip));
    const FVector Travel=Shot.Tip-Shot.From;
    const double Length=Travel.Size();
    const FVector Axis=Travel.GetSafeNormal(UE_SMALL_NUMBER,FVector::ForwardVector);
    const float Fade=1.f-FMath::SmoothStep(.008f,.17f,Shot.Released);
    const float Pulse=.76f+.17f*FMath::Sin(65.3f*Shot.Age)+.07f*FMath::Cos(143.f*Shot.Age);
    const double Unit=FMath::Clamp(Length/570.,.105,1.6);
    const double Width=ArcStyle->FilamentWidth;
    const int32 Tick=FMath::FloorToInt(Shot.Age*ArcStyle->FlashRate);
    FRandomStream R(ArcStyle->PatternSeed+GetTypeHash(Shot.Order)+211*Tick);
    SetArcLight(*Material,-Axis,Shot.Age,.28f*ArcStyle->FlashStrength*Fade,Pulse*Fade);
    FMesh Lines(FTransform::Identity);
    // Only the free end is luminous in flight. The receiving surface, sparks
    // and broad contact arc are created by the actual hit callback.
    if(Shot.Released<0.f)
    {
        Lines.Glow(FVector::ZeroVector,69.*Unit,.70f+.26f*Pulse,3.f);
        Lines.Glow(FVector::ZeroVector,27.*Unit,.72f,4.f);
    }
    if(Length>1.)
    {
        FVector U,V;
        Axis.FindBestAxisVectors(U,V);
        const FVector Start=-Travel;
        Lines.Glow(Start,7.5,.62f*Fade,3.f);
        // Open up the first bend in the player's view, even when the fist,
        // projectile and enemy line up. Keep both ends pinned to the poses.
        const FVector Bow=FVector::VectorPlaneProject(Outward,Axis).GetSafeNormal()*FMath::Min(105.,Length*.085);
        for(int Beam=0;Beam<2;++Beam)
        {
            if(Beam && R.FRand()>.79f) break;
            const double Bend=FMath::Min(92.,Length*.057)*(Beam?1.28:1.);
            auto Path=Leader(Start,FVector::ZeroVector,-Axis,U,V,Bend,R);
            for(int32 I=1;I<Path.Num()-1;++I)
            {
                const double T=double(I)/(Path.Num()-1);
                Path[I]+=Bow*((Beam?.74:1.)*FMath::Sin(UE_DOUBLE_PI*T)*(1.-T));
            }
            const double W=Width*(Beam?.47:1.);
            Lines.Filament(Path,1.13*W,10.3*Unit*W,(Beam?.51f:.98f)*Fade,R,.04f);
            if(Beam) continue;
            for(int I=0;I<3;++I)
            {
                const int J=R.RandRange(3,44),K=FMath::Min(63,J+R.RandRange(6,19));
                const FVector Side=R.VRand()*(Bend*R.FRandRange(.25f,.87f));
                Lines.Filament(Channel(Path[J],Path[K],Side,Bend*.24,16,R),
                    (.42+J*.071)*W,(.36+K*.042)*W,.44f*Fade,R,.72f);
            }
            // Short wisps of ionised air disperse along the same centreline.
            for(int K:{12,39,57})
            {
                const float T=FMath::Frac(.17f*K+Shot.Age*3.8f);
                const double Radius=FMath::Min(42.,(2.+Length*K*.0014)*ArcStyle->SmokeSpread);
                Lines.Glow(Path[K],Radius,.41f*Fade*ArcStyle->SmokeDensity,8.f+T,FVector::ZeroVector,R.FRand());
            }
        }
    }
    Lines.Send(Mesh);
    Mesh->SetVisibility(!Lines.Indices.IsEmpty());
}

void FJXThunderGlove::DrawImpact(const FImpact& Hit)
{
    using namespace NatureArc;
    auto* Mesh=Hit.Arc.Mesh.Get();
    auto* Material=Hit.Arc.Material.Get();
    if(!Mesh || !Material) return;
    const FVector N=Hit.Normal;
    FVector X,Y;
    N.FindBestAxisVectors(X,Y);
    // Model in the original 235 cm space. The caller has already applied
    // the level and target multipliers to Radius. Scale the final mesh once.
    constexpr double ReferenceRadius=235.;
    Mesh->SetWorldTransform(FTransform(FQuat::Identity,Hit.Centre,FVector(Hit.Radius/ReferenceRadius)));
    FMesh Lines(FTransform::Identity);
    const float T=FMath::Clamp(Hit.Age/(Hit.bSmall?.42f:.78f),0.f,1.f);
    const float Fade=1.f-FMath::SmoothStep(.18f,.88f,T);
    const float Pulse=.76f+.17f*FMath::Sin(65.3f*Hit.Age)+.07f*FMath::Cos(143.f*Hit.Age);
    const float Strength=Hit.bSmall?.72f:1.f;
    SetArcLight(*Material,N,Hit.Age,Strength*ArcStyle->FlashStrength,0.f);
    const FVector Root=N*1.3;
    Lines.Glow(Root+N*2.,141.,(.71f+.18f*Pulse)*Fade*Strength,2.f);
    Lines.Glow(Root+N*2.5,45.,(.52f+.26f*Pulse)*Fade,4.f);

    // The body may have no query collision (hand, eye or chair). Grow T3_1
    // branches along the supplied tangent plane, lifting them into the air
    // and returning to the surface. Never raycast against the room behind it.
    const int Count=FMath::Clamp(ArcStyle->SurfaceBranches,0,9);
    const double Reach=FMath::Min(double(ArcStyle->SurfaceReach),ReferenceRadius);
    const int32 Seed=ArcStyle->PatternSeed+Hit.Seed*113;
    // A projectile makes a single contact. Let all spokes conduct during
    // that first, very short strike before returning to T3_1's staggered cycle.
    const float Strike=1.f-FMath::SmoothStep(.025f,.125f,Hit.Age);
    for(int I=0;I<Count && Fade>.01f;++I)
    {
        const float Clock=Hit.Age*ArcStyle->FlashRate*(.41f+.061f*I)+I*.564f;
        const int Frame=FMath::FloorToInt(Clock);
        FRandomStream R(Seed+I*193+Frame*131);
        const float Life=FMath::Frac(Clock);
        const float Energy=Fade*(.72f+.28f*R.FRand())*(1.f-(1.f-Strike)*FMath::SmoothStep(.42f,1.f,Life));
        if(Energy<.05f) continue;
        const double Phi=UE_TWO_PI*I/Count+R.FRandRange(-.55f,.55f)+Frame*.62;
        FVector Along=X*FMath::Cos(Phi)+Y*FMath::Sin(Phi);
        const double L=FMath::Min(ReferenceRadius,Reach*R.FRandRange(.56f,1.14f))*
            (.52+.48*FMath::SmoothStep(0.f,.15f,T));
        const int32 Steps=FMath::Clamp(FMath::CeilToInt(L/33.),3,8);
        const double Step=L/Steps;
        const double Arch=L*R.FRandRange(.061f,.37f);
        const double W=ArcStyle->FilamentWidth*R.FRandRange(.74f,1.28f)*(1.+.27*Strike);
        FVector Base=Root;
        TArray<FVector> Trail;
        Trail.Reserve(Steps*8+1);
        Trail.Add(Root);
        for(int J=1;J<=Steps;++J)
        {
            Along=Along.RotateAngleAxis(R.FRandRange(-23.f,23.f),N);
            Base+=Along*Step;
            const FVector Side=Along^N;
            const FVector Land=Base+N*(Arch*FMath::Sin(UE_PI*J/Steps)*R.FRandRange(.63f,1.20f));
            const auto Part=Channel(Trail.Last(),Land,Side*(Step*R.FRandRange(-.24f,.24f)),Step*.158,8,R);
            for(int K=1;K<=8;++K) Trail.Add(Part[K]+N*FMath::Max(0.,.88-Part[K].Dot(N)));
            if(J>1 && J<Steps && R.FRand()<.36f)
            {
                const FVector End=Base+Side*R.FRandRange(-44.f,44.f);
                Lines.Filament(Channel(Land,End,N*4.,4.,8,R),3.1*W,1.1*W,.54f*Energy,R,.65f);
            }
        }
        Lines.Filament(Trail,9.6*W,6.2*W,Energy,R,.33f);
        Lines.Glow(Trail.Last(),10.,.61f*Energy,4.f);
    }
    FRandomStream Air(Seed);
    for(int I=0;I<3;++I)
    {
        const float Age=FMath::Max(0.f,T-I*.07f);
        const float Density=FMath::SmoothStep(0.f,.105f,Age)*(1.f-FMath::SmoothStep(.12f,1.f,T));
        const FVector Drift=N*Air.FRandRange(23.f,52.f)+Air.VRand()*32.+FVector::UpVector*22.;
        const double Radius=Air.FRandRange(85.f,129.f)*ArcStyle->SmokeSpread;
        Lines.Glow(Root+Drift*Age,Radius*(1.17-.95*FMath::Exp(-Age*3.1f)),
            Strength*Density*ArcStyle->SmokeDensity*(1.f+.56f*Pulse),6.f+Age,FVector::ZeroVector,Air.FRand());
    }
    Lines.Send(Mesh);
    Mesh->SetVisibility(!Lines.Indices.IsEmpty());
}
