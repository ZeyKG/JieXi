#include "JXAstralDeathStorm.h"
#include "Components/PostProcessComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
// Small discharges precede each wide flash. The late cluster falls from above.
constexpr double Strikes[] = {.46, 1.40, 1.96, 2.80, 3.52, 4.28, 4.83, 5.17, 5.45};
constexpr int32 PulseIndices[] = {1,3,6};

struct FArcMesh
{
    TArray<FVector> Points;
    TArray<int32> Faces;
    TArray<FVector2D> UV;
    FVector Eye;
    FRandomStream& Noise;

    FVector Ribbon(FVector Start, FVector End, double Width, double Power, int32 Steps)
    {
        TArray<FVector, TInlineAllocator<33>> Path;
        Path.SetNum(Steps+1);
        Path[0]=Start;
        Path[Steps]=End;
        for (int32 Span=Steps; Span>1; Span/=2)
        {
            for (int32 I=0; I<Steps; I+=Span)
            {
                const FVector Delta=Path[I+Span]-Path[I];
                const FVector Offset=Noise.VRand();
                Path[I+Span/2]=(Path[I]+Path[I+Span])*.5 +
                    FVector::VectorPlaneProject(Offset,Delta.GetSafeNormal())*Delta.Size()*.185;
            }
        }
        const int32 Base=Points.Num();
        FVector PreviousSide=FVector::ZeroVector;
        for (int32 I=0; I<=Steps; ++I)
        {
            const FVector Tangent=Path[FMath::Min(I+1,Steps)]-Path[FMath::Max(I-1,0)];
            FVector Side=FVector::CrossProduct(Tangent,Eye-Path[I]).GetSafeNormal();
            if (FVector::DotProduct(Side,PreviousSide)<0.) Side=-Side;
            PreviousSide=Side;
            const FVector Half=Side*Width*Noise.FRandRange(.72f,1.18f);
            Points.Add(Path[I]-Half);
            Points.Add(Path[I]+Half);
            UV.Emplace(0.,Power);
            UV.Emplace(1.,Power);
            if (I==0) continue;
            const int32 J=Base+2*I;
            Faces.Append({J-2,J-1,J,J,J-1,J+1});
        }
        return Path[Steps/2];
    }
};
}

AJXAstralDeathStorm::AJXAstralDeathStorm()
{
    Lightning=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("ForkedLightning"));
    SetRootComponent(Lightning);
    Lightning->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Lightning->SetCastShadow(false);
    Lightning->SetCanEverAffectNavigation(false);
    Atmosphere=CreateDefaultSubobject<UStaticMeshComponent>(TEXT("ScatteredLight"));
    Atmosphere->SetupAttachment(Lightning);
    Atmosphere->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Atmosphere->SetCastShadow(false);
    Atmosphere->SetCanEverAffectNavigation(false);
    Atmosphere->SetRelativeScale3D(FVector(6.));
    Atmosphere->SetTranslucentSortPriority(120);
    Atmosphere->SetVisibility(false);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Sky(TEXT("/Game/VFX/Bullet/Astral/Storm/M_StormScattering.M_StormScattering"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Arc(TEXT("/Game/VFX/Bullet/Astral/Storm/M_StormArc.M_StormArc"));
    Atmosphere->SetStaticMesh(Sphere.Object);
    Atmosphere->SetMaterial(0,Sky.Object);
    Lightning->SetMaterial(0,Arc.Object);
    Fringe=CreateDefaultSubobject<UPostProcessComponent>(TEXT("OpticalDispersion"));
    Fringe->SetupAttachment(Lightning);
    Fringe->bUnbound=true;
    Fringe->Priority=100.f;
    Fringe->BlendWeight=0.f;
    Fringe->Settings.bOverride_SceneFringeIntensity=true;
    Fringe->Settings.SceneFringeIntensity=2.55f;
    Fringe->Settings.bOverride_ChromaticAberrationStartOffset=true;
    Fringe->Settings.ChromaticAberrationStartOffset=.08f;
}

void AJXAstralDeathStorm::BuildStrikes(int32 Stage,const FVector& Eye,double FloorZ)
{
    const FVector Core=GetActorLocation();
    const FVector Forward=(Core-Eye).GetSafeNormal2D();
    const FVector Side=FVector::CrossProduct(FVector::UpVector,Forward);
    const bool bFinal=Stage>=6;
    const int32 Count=Stage==6 ? 3 : Stage==3 ? 2 : 1;
    FArcMesh Mesh{{},{},{},Eye-Core,Random};
    const float FirstSide=Random.RandRange(0,1) ? 1.f : -1.f;
    for (int32 N=0; N<Count; ++N)
    {
        const float Sign=N%2==0 ? FirstSide : -FirstSide;
        const float Range=Random.FRandRange(230.f,460.f);
        const float Angle=FMath::DegreesToRadians(Random.FRandRange(11.f,32.f))*Sign;
        FVector Foot=Eye-Core+(Forward*FMath::Cos(Angle)+Side*FMath::Sin(Angle))*Range;
        Foot.Z=FloorZ-Core.Z+2.;
        const bool bFromAbove=bFinal && (Stage!=6 || N!=0);
        const FVector Top=bFromAbove ? Foot+FVector::UpVector*Random.FRandRange(380.f,690.f)+
            Side*Random.FRandRange(-140.f,140.f) : FVector::ZeroVector;
        const FVector Fork=FMath::Lerp(Top,Foot,Random.FRandRange(.52f,.75f))+
            Side*Random.FRandRange(-80.f,80.f)+FVector::UpVector*Random.FRandRange(18.f,82.f);
        const FVector UpperBranch=Mesh.Ribbon(Top,Fork,bFinal?8.:6.8,1.,32);
        const FVector LowerBranch=Mesh.Ribbon(Fork,Foot,bFinal?7.:5.8,1.,32);
        const FVector Junctions[]={UpperBranch,Fork,LowerBranch};
        for (int32 I=0; I<3; ++I)
        {
            FVector Tip=Foot+Side*Random.FRandRange(-125.f,125.f)+Forward*Random.FRandRange(-95.f,95.f);
            Tip.Z+=Random.FRandRange(0.f,38.f);
            Mesh.Ribbon(Junctions[I],Tip,3.-.45*I,.72,32);
            Mesh.Ribbon(Foot,Foot+(Tip-Foot)*FVector(1.,1.,0.),1.6,.6,8);
        }
    }
    Lightning->CreateMeshSection(0,Mesh.Points,Mesh.Faces,{},Mesh.UV,{},{},false);
}

void AJXAstralDeathStorm::Advance(double Age,const FVector& Eye,double FloorZ)
{
    if (!SkyMaterial)
    {
        SkyMaterial=Atmosphere->CreateDynamicMaterialInstance(0);
        ArcMaterial=Lightning->CreateDynamicMaterialInstance(0);
        Random.GenerateNewSeed();
    }
    if (!SkyMaterial || !ArcMaterial) return;
    int32 Current=INDEX_NONE;
    for (int32 I=0; I<UE_ARRAY_COUNT(Strikes) && Age>=Strikes[I]; ++I) Current=I;
    if (Current!=INDEX_NONE)
    {
        const double Elapsed=Age-Strikes[Current];
        const double Strength=(1.-FMath::SmoothStep(.065,.36,Elapsed))*
            FMath::Lerp(.60,1.,FMath::Square(FMath::Cos(Elapsed*19.)));
        if (Current!=StrikeIndex && Strength>0.) BuildStrikes(Current,Eye,FloorZ);
        StrikeIndex=Current;
        Lightning->SetVisibility(Strength>0.);
        ArcMaterial->SetScalarParameterValue(TEXT("Strength"),Strength);
    }
    const double Ionization=.036*FMath::SmoothStep(.10,.45,Age)*(1.-FMath::SmoothStep(5.5,6.1,Age));
    double Flash=Ionization, Travel=0.;
    for (const int32 Index : PulseIndices)
    {
        const double T=Age-Strikes[Index];
        if (T<0. || T>.88) continue;
        const double Peak=Index==6 ? 1. : Index==3 ? .82 : .68;
        Flash+=Peak*FMath::SmoothStep(0.,.075,T)*FMath::Exp(-3.8*FMath::Max(0.,T-.075))*
            (1.-FMath::SmoothStep(.63,.88,T));
        Travel=FMath::Clamp(T/.46,0.,1.);
    }
    Fringe->BlendWeight=Flash;
    Atmosphere->SetVisibility(Flash>.001);
    if (Flash>.001)
    {
        Atmosphere->SetWorldLocation(Eye);
        const FVector Direction=(GetActorLocation()-Eye).GetSafeNormal();
        SkyMaterial->SetVectorParameterValue(TEXT("Direction"),FLinearColor(Direction.X,Direction.Y,Direction.Z));
        SkyMaterial->SetScalarParameterValue(TEXT("Strength"),Flash);
        SkyMaterial->SetScalarParameterValue(TEXT("Travel"),Travel);
    }
}
