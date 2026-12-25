#include "JXWaterBolt.h"
#include "JXElementImpact.h"

#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "JXWaterSurface.h"
#if UE_WITH_PSO_PRECACHING
#include "LocalVertexFactory.h"
#include "PSOPrecache.h"
#endif
#include "JXWaterBoltGeometry.inl"
#include "JXWaterPressure.inl"

struct FJXWaterBoltMeshes
{
    JXTide::FSurface Film,Spray,Splash,Pressure;
};

AJXWaterBolt::AJXWaterBolt()
{
    PrimaryActorTick.bCanEverTick=false;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("WaterRelease")));
    Film=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("LensAndCollars"));
    Spray=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("MistAndDroplets"));
    Splash=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("ImpactShell"));
    BossPressure=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("BossPressure"));
    for(UProceduralMeshComponent* Part:{Film.Get(),Spray.Get(),Splash.Get(),BossPressure.Get()})
    {
        Part->SetupAttachment(RootComponent);
        Part->SetMobility(EComponentMobility::Movable);
        Part->SetCanEverAffectNavigation(false);
        Part->SetGenerateOverlapEvents(false);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetCastShadow(false);
    }
    SetActorEnableCollision(false);
    Splash->SetTranslucentSortPriority(2);
    Film->SetTranslucentSortPriority(3);
    Spray->SetTranslucentSortPriority(4);
    // Keep the broken, specular fronts readable through the T5.1 mist.
    BossPressure->SetTranslucentSortPriority(5);
    Bounce=CreateDefaultSubobject<UPointLightComponent>(TEXT("WaterBounce"));
    Bounce->SetupAttachment(RootComponent);
    Bounce->SetCastShadows(false);
    Bounce->SetLightingChannels(true,true,false);
    Bounce->bUseInverseSquaredFalloff=false;
    Bounce->LightFalloffExponent=3.6f;
    Bounce->SetLightColor(FLinearColor(.58f,.768f,1.f));
    Bounce->SetVisibility(false);
}

bool AJXWaterBolt::HasArt() const
{
    return FilmMaterial && SprayMaterial && SplashMaterial;
}

bool AJXWaterBolt::PrepareDrawing()
{
    if(!HasArt() || !GetWorld() || GetNetMode()==NM_DedicatedServer)return false;
    if(!Meshes)
    {
        Meshes=MakeShared<FJXWaterBoltMeshes>();
        FilmMID=UMaterialInstanceDynamic::Create(FilmMaterial,this);
        SprayMID=UMaterialInstanceDynamic::Create(SprayMaterial,this);
        SplashMID=UMaterialInstanceDynamic::Create(SplashMaterial,this);
        Film->SetMaterial(0,FilmMID);
        Spray->SetMaterial(0,SprayMID);
        Splash->SetMaterial(0,SplashMID);
        if(PressureMaterial)
        {
            PressureMID=UMaterialInstanceDynamic::Create(PressureMaterial,this);
            BossPressure->SetMaterial(0,PressureMID);
        }
        SetActorHiddenInGame(true);
#if UE_WITH_PSO_PRECACHING
        // Procedural mesh sections use the local vertex factory. Request the
        // pipelines during the glove intro, before the first visible section.
        if(FApp::CanEverRender() && IsComponentPSOPrecachingEnabled())
        {
            FPSOPrecacheParams Params;
            Film->SetupPrecachePSOParams(Params);
            for(UMaterialInterface* Art:{FilmMaterial.Get(),SprayMaterial.Get(),SplashMaterial.Get()})
                Art->PrecachePSOs(&FLocalVertexFactory::StaticType,Params);
            if(PressureMaterial)PressureMaterial->PrecachePSOs(&FLocalVertexFactory::StaticType,Params);
        }
#endif
    }
    return true;
}

bool AJXWaterBolt::BeginCast(FVector From,FVector Direction,FVector Palm,int32 Hand)
{
    if(!IsWaterIdle() || !PrepareDrawing())return false;
    ++ReleaseNumber;
    HandIndex=Hand;
    Origin=WaterCenter=From;
    Course=Direction.GetSafeNormal(UE_SMALL_NUMBER,FVector::ForwardVector);
    PalmOffset=Palm-Origin;
    SurfaceNormal=-Course;
    SetActorTransform(FTransform(FQuat::Identity,Origin));
    TravelAge=ImpactAge=SplashRadius=0.f;
    bTravelling=bTail=bPendingDraw=true;
    bSplashing=bTarget=bBossWave=bSmallEnemy=false;
    ExposureWeight=1.f;
    SetActorHiddenInGame(false);
    return true;
}

void AJXWaterBolt::AdvanceDrivenFlight(FVector Position,float Age)
{
    if(!bTravelling)return;
    WaterCenter=Position;
    TravelAge=FMath::Max(TravelAge,Age);
    bPendingDraw=true;
}

void AJXWaterBolt::EndDrivenFlight()
{
    if(!bTravelling)return;
    bTravelling=false;
    bPendingDraw=true;
}

void AJXWaterBolt::SplashAt(FVector Point,FVector Normal,float RadiusCm,bool bOnTarget)
{
    if(!bTravelling)return;
    EndDrivenFlight();
    WaterCenter=Point;
    SurfaceNormal=Normal.GetSafeNormal(UE_SMALL_NUMBER,-Course);
    SplashRadius=FMath::Max(1.f,RadiusCm*SplashScale);
    bSplashing=true;
    bTarget=bOnTarget;
    ImpactAge=0.f;
    // The concert passes bOnTarget only for confirmed enemy hits.
    if(bTarget && AccentuateBossHit())
        UE_LOG(LogTemp,Verbose,TEXT("JX_WATER pressure hand=%d target=%d radius=%.1f"),HandIndex,bTarget,SplashRadius);
}

void AJXWaterBolt::SplashAtSmallEnemy(FVector Point,FVector Normal,float RadiusCm)
{
    if(!bTravelling)return;
    // Keep the confirmed-hit pressure front. Instant contacts need neither
    // the release rings at the palm nor the wake of an outgoing projectile.
    bSmallEnemy=true;
    bTail=false;
    SplashAt(Point,Normal,RadiusCm,true);
}

float AJXWaterBolt::SplashWeight() const
{
    return JXElementImpact::Weight(ImpactAge);
}

bool AJXWaterBolt::AccentuateBossHit()
{
    if(!bSplashing || !bTarget || bBossWave || !bPendingDraw || !PressureMID || PressureStrength<=0.f)return false;
    bBossWave=true;
    return true;
}

void AJXWaterBolt::ResolveOverlap(TConstArrayView<TWeakObjectPtr<AJXWaterBolt>> Pool)
{
    float Extra=0.f;
    for(const auto& Slot:Pool)
    {
        const AJXWaterBolt* Other=Slot.Get();
        if(!Other || Other==this || !Other->bSplashing)continue;
        const double Extent=FMath::Min(SplashRadius,Other->SplashRadius);
        const double Gap=FVector::Distance(WaterCenter,Other->WaterCenter)/Extent;
        Extra+=JXTide::Fade(.09,.865,Gap)*JXTide::Fade(.013,.297,FMath::Abs(ImpactAge-Other->ImpactAge));
    }
    ExposureWeight=1.f/(1.f+.817f*Extra);
}

void AJXWaterBolt::ClearWater()
{
    bTravelling=bSplashing=bTail=bPendingDraw=bBossWave=bSmallEnemy=false;
    Film->ClearAllMeshSections();
    Spray->ClearAllMeshSections();
    Splash->ClearAllMeshSections();
    BossPressure->ClearAllMeshSections();
    Bounce->SetVisibility(false);
    SetActorHiddenInGame(true);
}

void AJXWaterBolt::PresentCast(float DeltaSeconds,bool bPaused)
{
    if(IsWaterIdle())return;
    if(IsHidden()!=bPaused)SetActorHiddenInGame(bPaused);
    if(bPaused)return;
    // The swept position and travel time belong to the song clock. Draw the
    // exact contact before integrating the splash, even for a one-step hit.
    if(!bTravelling && !bPendingDraw)
    {
        const float Dt=FMath::Max(0.f,DeltaSeconds);
        TravelAge+=Dt;
        if(bSplashing)ImpactAge+=Dt;
    }
    bPendingDraw=false;
    if(TravelAge>=JXWater::TailDuration)bTail=false;
    if(ImpactAge>=JXElementImpact::Duration)bSplashing=bBossWave=false;
    if(IsWaterIdle())
    {
        ClearWater();
        return;
    }
    Draw();
}

void AJXWaterBolt::Illuminate(FVector At,float Range,float Strength)
{
    const bool bActive=Strength>.011f;
    if(bActive)
    {
        Bounce->SetRelativeLocation(At);
        Bounce->SetAttenuationRadius(Range);
        Bounce->SetIntensity(Strength);
    }
    if(Bounce->IsVisible()!=bActive)Bounce->SetVisibility(bActive);
}

void AJXWaterBolt::Draw()
{
    using namespace JXWater;
    const double Seed=Fr(.381966011*ReleaseNumber+.3117*HandIndex);
    const double R=FMath::Max(1.f,OrbRadius);
    auto& L=Meshes->Film;
    auto& Mist=Meshes->Spray;
    auto& Impact=Meshes->Splash;
    L.Begin();
    Mist.Begin();
    Impact.Begin();
    L.bHoldLayout=Mist.bHoldLayout=true;
    FilmMID->SetScalarParameterValue(TEXT("FlowTime"),TravelAge);
    SprayMID->SetScalarParameterValue(TEXT("FlowTime"),TravelAge);
    if(bTail)
    {
        // An extended fist can overtake the first collar in close rooms. Start
        // at the palm and clear the knuckles during the first 35 milliseconds.
        const FVector Grip=PalmOffset.GetClampedToMaxSize(16.);
        const double Extension=Ease(.0,.035,TravelAge)*Ease(.0,10.,Grip.Size());
        const FVector Ray=Normal(Course-Grip*.009);
        const FVector Mouth=PalmOffset+Extension*(Course*(R*.91)-Grip*.363);
        const double Reach=bSplashing && !bTarget?FMath::Max(.0,(WaterCenter-Origin-Mouth)|Ray):1.e6;
        const double Width=R*RingScale*(1.-.166*Extension);
        Release(L,Mist,Mouth,Ray,Width,FMath::Max(.013,double(TravelAge)),Seed,
            FilmStrength*(1.+.46*Extension),SprayStrength,Reach,HandIndex);
    }
    const float Weight=SplashWeight();
    if(!bSmallEnemy && (bTravelling || bSplashing || bTail))
        Wake(L,Mist,Course,FVector::Distance(WaterCenter,Origin),R,TravelAge,Seed,FilmStrength,bTravelling);
    if(bTravelling)
    {
        const double Range=FVector::Distance(WaterCenter,Origin);
        // Ease from the hand into the driven centre only during the first
        // centimetres. Long shots retain a small, legible angular footprint.
        const FVector Head=WaterCenter-Origin+(PalmOffset+Course*(R*.76))*Fade(.0,68.,Range);
        const double Size=FMath::Sqrt(R*R+Sq(.0111*Range));
        Travelling(L,Mist,Head,Course,Size,TravelAge,Seed,FilmStrength,SprayStrength);
        Illuminate(Head,Size*5.4,.48*FilmStrength);
    }
    else if(bSplashing)
    {
        // Very short contacts end before the head has fully opened.
        const double Proximity=Fade(285.,685.,FVector::Distance(WaterCenter,Origin));
        const double Gain=SplashStrength*ExposureWeight*(1.+.336*Proximity)*Weight;
        const int32 FirstSpray=Mist.P.Num();
        const FStrike Hit(WaterCenter-Origin,SurfaceNormal,Course,SplashRadius,bTarget);
        SplashMID->SetScalarParameterValue(TEXT("ImpactFrame"),ImpactAge*30.f);
        // The wet head collapses into the first spray. It has no second hit or delayed pulse.
        if(!bSmallEnemy && ImpactAge<.096f)
        {
            const double Burst=Fade(.0,.096,ImpactAge);
            const double Size=FMath::Min(.77*double(SplashRadius),FMath::Sqrt(R*R+Sq(.011*FVector::Distance(Origin,WaterCenter)))*5.);
            Aerate(L,Mist,Hit.Point+SurfaceNormal*Size*.38,Course,Size*(.67+.33*Burst),ImpactAge,Seed,Gain*Burst*.23);
        }
        Footprint(L,Hit,ImpactAge,Seed,Gain);
        Fronts(Impact,Hit,ImpactAge,Gain);
        Crown(L,Mist,Hit,ImpactAge,Gain*SprayStrength,Seed);
        // Preserve the soft boundary even without a mobile scene-depth read.
        // The spray shader interpolates signed height before clipping it.
        if(!bTarget)
        {
            for(int32 i=FirstSpray;i<Mist.P.Num();++i)
            {
                const double Height=(Mist.P[i]-Hit.Point)|SurfaceNormal;
                const double Band=SplashRadius*(Mist.Mode[i].X<1.5?.029:.113);
                Mist.Flow[i].Y=Height/Band-1.;
            }
        }
        const double Warm=Bell((ImpactAge-.035)/.079);
        const double Pulse=bBossWave?PressureStrength*(3.1*Bell(ImpactAge/.031)+1.46*Bell((ImpactAge-.112)/.069)+.24*Bell((ImpactAge-.29)/.16)):0.;
        Illuminate(Hit.Point+SurfaceNormal*((bBossWave?.32:.133)*SplashRadius),(1.56+Pulse*.36)*SplashRadius,
                   Gain*((bTarget?.61:1.)*(1.74*Warm+.19*Bell(ImpactAge/.228))+Pulse));
    }
    else Illuminate(FVector::ZeroVector,0.f,0.f);
    L.Send(Film);
    Mist.Send(Spray);
    Impact.Send(Splash);
    if(bBossWave && bSplashing)
    {
        auto& Pressure=Meshes->Pressure;
        Pressure.Begin();
        JXWaterPressure::Wave(Pressure,WaterCenter-Origin,Course,SurfaceNormal,
            SplashRadius*PressureScale,ImpactAge,PressureStrength*ExposureWeight*Weight,Seed,bSmallEnemy);
        Pressure.Send(BossPressure);
    }
    else if(BossPressure->GetNumSections()) BossPressure->ClearAllMeshSections();
}
