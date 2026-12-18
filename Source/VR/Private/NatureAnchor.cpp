#include "NatureAnchor.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "ProceduralMeshComponent.h"
#include "NatureAnchorShape.inl"

struct FAnchorSurfaces
{
    AnchorShape::FSurface Fluid, Light;
};

ANatureAnchor::ANatureAnchor()
{
    PrimaryActorTick.bCanEverTick=true;
    PrimaryActorTick.bStartWithTickEnabled=false;
    PrimaryActorTick.TickGroup=TG_PostPhysics;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("BetweenPalms")));
    Currents=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("WaterCurrents"));
    Radiance=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("LightAndFoam"));
    for(UProceduralMeshComponent* M:{Currents.Get(),Radiance.Get()})
    {
        M->SetupAttachment(RootComponent);
        M->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        M->SetGenerateOverlapEvents(false);
        M->SetCastShadow(false);
        M->SetCanEverAffectNavigation(false);
        M->SetTranslucentSortPriority(M==Currents.Get()?1:2);
    }
    Bounce=CreateDefaultSubobject<UPointLightComponent>(TEXT("WaterBounce"));
    Bounce->SetupAttachment(RootComponent);
    Bounce->SetMobility(EComponentMobility::Movable);
    Bounce->SetCastShadows(false);
    Bounce->SetLightingChannels(true,true,false);
    Bounce->bUseInverseSquaredFalloff=false;
    Bounce->LightFalloffExponent=4.f;
    Bounce->SetAttenuationRadius(59.f);
    Bounce->SetLightColor(FLinearColor(.65f,.81f,1.f));
    Bounce->SetVisibility(false);
}
void ANatureAnchor::BeginPlay()
{
    Super::BeginPlay();
    if(bAutoCharge) StartCharge();
}
void ANatureAnchor::EndPlay(const EEndPlayReason::Type Reason)
{
    StopCharge();
    Super::EndPlay(Reason);
}
void ANatureAnchor::StartCharge()
{
    if(!GetWorld() || GetNetMode()==NM_DedicatedServer || !CurrentMaterial || !LightMaterial) return;
    if(bCharging) StopCharge();
    Water=UMaterialInstanceDynamic::Create(CurrentMaterial,this);
    Shine=UMaterialInstanceDynamic::Create(LightMaterial,this);
    Currents->SetMaterial(0,Water);
    Radiance->SetMaterial(0,Shine);
    bCharging=true;
    RewindCharge();
    SetActorTickEnabled(true);
    Draw();
}
void ANatureAnchor::RewindCharge()
{
    for(auto& FX:Pool) if(IsValid(FX.Get()) && FX->IsActive()) FX->DeactivateImmediate();
    Bounce->SetVisibility(false);
    ChargeFraction=TimeHeld=SprayWait=0.f;
    Clock=0.;
    NextSlot=0;
}
void ANatureAnchor::ConfigureForGlove(float GatherSeconds)
{
    if(!bCharging) return;
    bGlove=true;
    SetActorTickEnabled(false);
    SetChargeHidden(true);
    bPalmLight=false;
    GatherTime=GatherSeconds;
    OrbitRadius=16.6f;
    CurrentStrength=1.65f;
    FoamStrength=1.45f;
    CoreIntensity=1.05f;
    GlyphStrength=1.25f;
    // The fist occludes the original optical centre. Preserve the silver highlights
    // and bring out the water film without refracting the full-width background.
    Water->SetVectorParameterValue(TEXT("Tint"),FLinearColor(.28f,.69f,1.f));
    Water->SetScalarParameterValue(TEXT("Thickness"),1.45f);
    Water->SetScalarParameterValue(TEXT("Bend"),.42f);
    Water->SetScalarParameterValue(TEXT("Glints"),2.25f);
    Shine->SetVectorParameterValue(TEXT("Tint"),FLinearColor(.37f,.75f,1.f));
    Shine->SetScalarParameterValue(TEXT("Caustics"),2.25f);
    Shine->SetScalarParameterValue(TEXT("Star"),1.35f);
    Shine->SetScalarParameterValue(TEXT("Shaft"),8.f);
    Shine->SetScalarParameterValue(TEXT("Spritz"),1.6f);
}
void ANatureAnchor::SetChargeHidden(bool bHide)
{
    if(IsHidden()==bHide) return;
    SetActorHiddenInGame(bHide);
    for(auto& FX:Pool) if(IsValid(FX.Get()) && FX->IsActive()) FX->SetPaused(bHide);
}
void ANatureAnchor::StopCharge()
{
    bCharging=false;
    SetActorTickEnabled(false);
    Bounce->SetVisibility(false);
    Currents->ClearAllMeshSections();
    Radiance->ClearAllMeshSections();
    Surfaces.Reset();
    for(auto& FX:Pool) if(IsValid(FX.Get())) FX->DestroyComponent();
    Pool.Reset();
    Ages.Reset();
    ChargeFraction=TimeHeld=0.f;
}
void ANatureAnchor::Tick(float Dt)
{
    Super::Tick(Dt);
    AdvanceCharge(Dt);
}
void ANatureAnchor::AdvanceCharge(float Seconds)
{
    if(!bCharging) return;
    const float Dt=FMath::Max(Seconds,0.f);
    const float Gather=FMath::Max(GatherTime,.1f);
    const float Left=FMath::Max(0.f,Gather-TimeHeld);
    const float Early=FMath::Min(Dt,Left);
    // For gloves, end the refill at the full current (frame 64), past the first crest at 58.
    const double GatherEnd=bGlove?.9:.7;
    Clock+=GatherEnd*Early/Gather+(Dt-Early)*FMath::Clamp(FlowSpeed,.25f,3.f);
    TimeHeld+=Dt;
    ChargeFraction=FMath::Min(1.f,TimeHeld/Gather);
    Spray(Dt);
    Draw();
}
void ANatureAnchor::Spray(float Dt)
{
    if(!GetWorld() || !SpraySystem) return;
    const bool Preview=!GetWorld()->IsGameWorld();
    if(Preview && Dt>0)
        for(int I=0;I<Pool.Num();++I)
        {
            Ages[I]+=Dt;
            if(Ages[I]<.8f && IsValid(Pool[I].Get()))
            {
                const int N=FMath::Clamp(FMath::RoundToInt(60*Dt),1,8);
                Pool[I]->AdvanceSimulation(N,Dt/N);
                Pool[I]->SetComponentTickEnabled(false);
            }
        }
    SprayWait-=Dt;
    if(Clock<.62 || SprayWait>0.f) return;
    SprayWait=FMath::Max(.02f,SprayWait<-.1f?.16f:SprayWait+.16f);
    const int I=NextSlot++%6;
    if(Pool.Num()<=I){Pool.SetNum(I+1);Ages.SetNumZeroed(I+1);}
    if(!IsValid(Pool[I].Get()))
    {
        auto* FX=NewObject<UNiagaraComponent>(this,NAME_None,RF_Transient);
        FX->SetAutoDestroy(false);
        FX->SetAutoActivate(false);
        FX->SetForceSolo(Preview);
        FX->SetAsset(SpraySystem);
        FX->SetupAttachment(RootComponent);
        FX->RegisterComponent();
        Pool[I]=FX;
    }
    auto* FX=Pool[I].Get();
    FX->SetRelativeRotation(FRotator(0.,NextSlot*137.508,0.));
    FX->SetRandomSeedOffset((41527+NextSlot*349)&65535);
    FX->Activate(true);
    Ages[I]=0.f;
    if(Preview){FX->SetComponentTickEnabled(false);FX->AdvanceSimulation(1,.001f);}
}
void ANatureAnchor::Draw()
{
    using namespace AnchorShape;
    // Retain the large CPU buffers across frames and punches on each hand.
    if(!Surfaces) Surfaces=MakeShared<FAnchorSurfaces>();
    FSurface& Fluid=Surfaces->Fluid;
    FSurface& Light=Surfaces->Light;
    Fluid.Reset(GetActorQuat());
    Light.Reset(GetActorQuat());
    FPhase Phase(Clock);
    if(bGlove) Phase.Flash*=.35;
    for(auto* Mat:{Water.Get(),Shine.Get()})
    {
        Mat->SetScalarParameterValue(TEXT("FlowTime"),Clock);
        Mat->SetScalarParameterValue(TEXT("Surge"),Phase.Flash);
        Mat->SetScalarParameterValue(TEXT("Dispersion"),Dispersion);
    }
    Bounce->SetVisibility(bPalmLight && Phase.Glow>.001);
    Bounce->SetIntensity(CoreIntensity*Phase.Glow*(2.1f+5.8f*Phase.Flash+.84f*Phase.Wave));
    Converge(Fluid,Light,Phase);
    Orbit(Fluid,Light,Phase,FMath::Clamp(OrbitRadius,7.f,40.f),CurrentStrength,bGlove);
    Fountain(Fluid,Light,Phase,FoamStrength,bGlove);
    Beacon(Light,Phase,CoreIntensity,GlyphStrength,Dispersion);
    Fluid.Send(Currents);
    Light.Send(Radiance);
}
