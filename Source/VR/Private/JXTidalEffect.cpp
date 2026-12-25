#include "JXTidalEffect.h"
#include "JXFractureRoom.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"
#include "JXTidalGeometry.inl"
#include "JXTidalCast.inl"

struct FJXTideMeshes
{
    JXTide::FSurface Water,Light,Plume;
    void Begin(FQuat Orientation=FQuat::Identity)
    {
        Water.Begin(Orientation);
        Light.Begin(Orientation);
        Plume.Begin(Orientation);
    }
};

AJXTidalEffect::AJXTidalEffect()
{
    PrimaryActorTick.bCanEverTick=false;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("TideOrigin")));
    Currents=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("LivingWater"));
    Breakers=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("BreakingWave"));
    Spray=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("SurfaceSpray"));
    Anchor=CreateDefaultSubobject<UStaticMeshComponent>(TEXT("TidalAnchor"));
    UPrimitiveComponent* Parts[]={Currents.Get(),Spray.Get(),Breakers.Get(),Anchor.Get()};
    for(UPrimitiveComponent* Part:Parts)
    {
        Part->SetupAttachment(RootComponent);
        Part->SetMobility(EComponentMobility::Movable);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetGenerateOverlapEvents(false);
        Part->SetCanEverAffectNavigation(false);
        Part->SetCastShadow(false);
    }
    SetActorEnableCollision(false);
    Breakers->SetTranslucentSortPriority(2);
    Currents->SetTranslucentSortPriority(3);
    Spray->SetTranslucentSortPriority(4);
    Anchor->SetVisibility(false);
    Bounce=CreateDefaultSubobject<UPointLightComponent>(TEXT("TideReflection"));
    Bounce->SetupAttachment(RootComponent);
    Bounce->SetCastShadows(false);
    Bounce->SetLightingChannels(true,true,false);
    Bounce->bUseInverseSquaredFalloff=false;
    Bounce->LightFalloffExponent=3.4f;
    Bounce->SetVisibility(false);
}

bool AJXTidalEffect::HasArt() const
{
    return HasGloveArt() && BreakerMaterial && IronMaterial && AnchorModel;
}

bool AJXTidalEffect::Prepare(bool bHand)
{
    if(!(bHand ? HasGloveArt() : HasArt()) || !GetWorld() || GetNetMode()==NM_DedicatedServer) return false;
    if(!Meshes) Meshes=MakeShared<FJXTideMeshes>();
    if(!WaterMID)
    {
        WaterMID=UMaterialInstanceDynamic::Create(CurrentMaterial,this);
        SprayMID=UMaterialInstanceDynamic::Create(SprayMaterial,this);
        Currents->SetMaterial(0,WaterMID);
        Spray->SetMaterial(0,SprayMID);
    }
    if(!bHand && !BreakerMID)
    {
        BreakerMID=UMaterialInstanceDynamic::Create(BreakerMaterial,this);
        IronMID=UMaterialInstanceDynamic::Create(IronMaterial,this);
        Breakers->SetMaterial(0,BreakerMID);
        Anchor->SetStaticMesh(AnchorModel);
        Anchor->SetMaterial(0,IronMID);
    }
    return true;
}

void AJXTidalEffect::Reflect(const FVector& At,float Radius,float Strength,bool bWarm)
{
    const bool bShow=Strength>.012f;
    if(bShow)
    {
        Bounce->SetRelativeLocation(At);
        Bounce->SetLightColor(bWarm?FLinearColor(1.f,.87f,.71f):FLinearColor(.65f,.821f,1.f));
        Bounce->SetAttenuationRadius(Radius);
        Bounce->SetIntensity(Strength);
    }
    if(Bounce->IsVisible()!=bShow)Bounce->SetVisibility(bShow);
}

bool AJXTidalEffect::ConfigureForGlove(int32 Hand,float GatherSeconds)
{
    if(!IsWaterIdle() || !Prepare(true))return false;
    GatherTime=FMath::Max(GatherSeconds,.1f);
    bGlove=true;
    HandIndex=Hand;
    Cycle=0;
    RewindCharge();
    SetActorHiddenInGame(true);
    return true;
}

void AJXTidalEffect::RewindCharge()
{
    TimeHeld=ChargeFraction=0.f;
    Bounce->SetVisibility(false);
    ++Cycle;
}

void AJXTidalEffect::AdvanceCharge(float Seconds)
{
    if(!bGlove)return;
    TimeHeld+=FMath::Max(0.f,Seconds);
    const float Gather=Cycle==1?FMath::Max(GatherTime,InitialGatherSeconds):GatherTime;
    ChargeFraction=FMath::Min(TimeHeld/Gather,1.f);
    WaterCenter=GetActorLocation();
    Meshes->Begin(GetActorQuat());
    JXTide::Palm(Meshes->Water,Meshes->Light,TimeHeld,Gather,HandIndex?1.:-1.,FoamStrength,Cycle);
    const double Time=JXTide::CrestAge(TimeHeld,Gather,HandIndex?1.:-1.,Cycle);
    const double Pulse=JXTide::Bell((JXTide::Fr(Time/.4+.5)-.5)*4.1);
    const double Flash=JXTide::Bell((ChargeFraction-.774)/.108);
    WaterMID->SetScalarParameterValue(TEXT("CrestFrame"),float(JXTide::Fr((Time*30.+5.)/60.)*60.));
    WaterMID->SetScalarParameterValue(TEXT("FlowTime"),TimeHeld);
    SprayMID->SetScalarParameterValue(TEXT("FlowTime"),TimeHeld);
    Meshes->Water.Send(Currents);
    Meshes->Light.Send(Spray);
    const double Scale=GetActorScale3D().GetAbsMax();
    Reflect(FVector::ZeroVector,25.*Scale,ChargeFraction*(.52+.21*Pulse+1.14*Flash));
}

bool AJXTidalEffect::BeginCast(FVector From,FVector Direction,FVector Palm,int32 Hand)
{
    if(!IsWaterIdle() || !Prepare(false))return false;
    HandIndex=Hand;
    ++Cycle;
    Origin=WaterCenter=From;
    Course=Direction.GetSafeNormal(UE_SMALL_NUMBER,FVector::ForwardVector);
    // The visible launch follows the posing hand, while the hit tests continue
    // to start at the original swept position, including in tracked play.
    Lip=Palm-Origin;
    SetActorTransform(FTransform(FQuat::Identity,Origin));
    SetActorHiddenInGame(false);
    TravelAge=ImpactAge=ReleaseAge=0.f;
    AnchorHeight=0.f;
    ExposureWeight=1.f;
    MetalRetreat=0.f;
    TargetOffset=0.f;
    bTarget=false;
    bTravelling=bPendingDraw=bTail=true;
    return true;
}

void AJXTidalEffect::AdvanceDrivenFlight(FVector Position,float Age)
{
    if(!bTravelling)return;
    WaterCenter=Position;
    TravelAge=FMath::Max(0.f,Age);
    bPendingDraw=true;
}

void AJXTidalEffect::EndDrivenFlight()
{
    if(!bTravelling)return;
    bTravelling=false;
    bPendingDraw=true;
    ReleaseAge=0.f;
}

void AJXTidalEffect::SplashAt(FVector Point,FVector Normal,float HeightCm,bool bOnTarget)
{
    if(!bTravelling)return;
    EndDrivenFlight();
    WaterCenter=Point;
    SurfaceNormal=Normal.GetSafeNormal(UE_SMALL_NUMBER,-Course);
    AnchorHeight=FMath::Max(1.f,HeightCm*AnchorScale);
    bTarget=bOnTarget;
    bSplashing=true;
    ImpactAge=0.f;
}

// Fit the iron to the visible opening in front of a distant character.
// Query the rendered shards once per contact. Never move the impact, the
// trajectory or the player's aim, and never draw the effect through a wall.
void AJXTidalEffect::FitToOpening(const UJXFractureRoom& Room,FVector Eye)
{
    if(!bTarget || !bSplashing)return;
    const JXTide::FContactPose Pose(WaterCenter,SurfaceNormal,Course,AnchorHeight,true);
    const auto Blocked=[&](double Level)
    {
        int32 Wall;
        FVector Obstacle;
        return Room.TraceVisibleRoom(Eye,Pose.At(0.,Level,.196),Wall,Obstacle);
    };
    const bool bAbove=Blocked(.533),bBelow=Blocked(-.47);
    if(!bAbove && !bBelow)return;
    if(bAbove && bBelow)AnchorHeight*=.68f;
    else if(bAbove)
    {
        TargetOffset=Blocked(.044)?-.575f:-.36f;
        if(Blocked(-1.05))AnchorHeight*=.714f;
    }
    else
    {
        TargetOffset=.31f;
        if(Blocked(.865))AnchorHeight*=.79f;
    }
    UE_LOG(LogTemp,Verbose,TEXT("JX_WATER aperture above=%d below=%d offset=%.3f height=%.1f"),
        bAbove,bBelow,TargetOffset,AnchorHeight);
}

// Repeated hits can occupy exactly the same world-space point. Keep both
// contact clocks, with a single readable settled silhouette between them.
void AJXTidalEffect::ResolveOverlap(TConstArrayView<TWeakObjectPtr<AJXTidalEffect>> Pool,int32 Index)
{
    float Neighbours=0.f;
    for(int32 I=0;I<Pool.Num();++I)
    {
        const AJXTidalEffect* Other=Pool[I].Get();
        if(!Other || I==Index || !Other->bSplashing)continue;
        const double H=FMath::Min(AnchorHeight,Other->AnchorHeight);
        const double Gap=FVector::Distance(WaterCenter,Other->WaterCenter)/H;
        if(Gap>.69)continue;
        const float Delay=ImpactAge-Other->ImpactAge;
        const float Near=JXTide::Fade(.15,.69,Gap);
        Neighbours+=Near*JXTide::Fade(.05,.63,FMath::Abs(Delay));
        if(Delay<0.f || (Delay==0.f && I>Index))continue;
        const float Rising=JXTide::Ease(.36,.589,Other->ImpactAge);
        const float Fallen=JXTide::Ease(1.115,1.32,ImpactAge);
        const float Joined=JXTide::Fade(.018,.135,Delay)*JXTide::Fade(.013,.23,Gap);
        MetalRetreat=FMath::Max(MetalRetreat,Rising*FMath::Max(Joined,Near*Fallen));
    }
    ExposureWeight=1.f/FMath::Sqrt(1.f+.78f*Neighbours);
}

void AJXTidalEffect::ClearWater()
{
    bGlove=bTravelling=bSplashing=bPendingDraw=bTail=false;
    Currents->ClearAllMeshSections();
    Spray->ClearAllMeshSections();
    Breakers->ClearAllMeshSections();
    Anchor->SetVisibility(false);
    Bounce->SetVisibility(false);
    SetActorHiddenInGame(true);
}

void AJXTidalEffect::PresentCast(float DeltaSeconds,bool bPaused)
{
    if(bGlove || IsWaterIdle()) return;
    if(IsHidden()!=bPaused)SetActorHiddenInGame(bPaused);
    if(bPaused)return;
    // Show the very first contact even on a frame that spanned a complete
    // sweep. Never integrate the travel independently of the concert clock.
    if(!bPendingDraw && !bTravelling)
    {
        const float Dt=FMath::Max(0.f,DeltaSeconds);
        ReleaseAge+=Dt;
        TravelAge+=Dt;
        if(bSplashing)ImpactAge+=Dt;
        if(ReleaseAge>=.27f) bTail=false;
        if(bSplashing && ImpactAge>=2.72f)bSplashing=false;
        if(IsWaterIdle())
        {
            ClearWater();
            return;
        }
    }
    DrawCast();
    bPendingDraw=false;
}

void AJXTidalEffect::DrawCast()
{
    using namespace JXTide;
    Meshes->Begin();
    const double Phase=Fr(Cycle*.381966+HandIndex*.5163);
    FSurface& Fluid=Meshes->Water;
    FSurface& Light=Meshes->Light;
    WaterMID->SetScalarParameterValue(TEXT("FlowTime"),TravelAge);
    SprayMID->SetScalarParameterValue(TEXT("FlowTime"),TravelAge);
    if(bTravelling || bTail)
        JXTide::Cast(Fluid,Light,Lip,WaterCenter-Origin,Course,TravelAge,ReleaseAge,bTravelling,Phase,FoamStrength,
            bSplashing && !bTarget?SurfaceNormal:FVector::ZeroVector);

    if(bSplashing)
    {
        const double T=FMath::IsNearlyEqual(ImpactAge,1.1f,.0001f)?1.10:double(ImpactAge),H=AnchorHeight;
        const double F=75.+T*30.;
        const FContactPose Pose(WaterCenter-Origin,SurfaceNormal,Course,H,bTarget);
        const double Power=SplashStrength*ExposureWeight;
        BreakerMID->SetScalarParameterValue(TEXT("ImpactFrame"),T*30.);
        Break(Meshes->Plume,Pose,T,Power);
        Undertow(Fluid,Light,Pose,T,Power,Phase);
        Burst(Fluid,Light,Pose,T,false,Power,Phase);
        Burst(Fluid,Light,Pose,T-1.10,true,Power,Fr(Phase+.41));

        // The visible lower bow precedes the eye. Anticipation at f105,
        // acceleration through f106/107 and a hard stop exactly on f108.
        const bool bSolid=F>=89. && F<155. && MetalRetreat<.998f;
        if(Anchor->IsVisible()!=bSolid) Anchor->SetVisibility(bSolid);
        if(bSolid)
        {
            double Lift=.834*Ease(81.,96.,F)+.129*Ease(104.,105.,F);
            if(F>=105.) Lift=.963-1.035*Sq(Sat((F-105.)/3.));
            // The foot sinks through the skin of water as the bright wake subsides.
            if(!bTarget)Lift-=.061*Ease(108.,112.6,F)-.017*Ease(115.,124.,F);
            // The bow embeds in a floor. On a moving target, the centre of
            // the shank strikes the contact point, inside the wall opening.
            if(bTarget)Lift=Lift*.71-.425+TargetOffset;
            const double Tilt=.067*Fade(101.,108.,F)+.013*Bell((F-110.)/1.68);
            const FVector Up=Normal(Pose.Up*C(Tilt)+Pose.Right*S(Tilt));
            const FVector Pivot=Pose.At(-.041*Fade(100.,107.,F),Lift,bTarget?.196:.025);
            Drawdown(Light,Pivot,Up,Pose.Face,H,F,Power*(1.-MetalRetreat),bTarget);
            const FVector Size=AnchorModel->GetBoundingBox().GetSize();
            const FQuat Align=FRotationMatrix::MakeFromXZ(-Pose.Face,Up).ToQuat();
            const FQuat MeshFrame=Size.X>Size.Y?FQuat(Z,UE_HALF_PI):FQuat::Identity;
            const double Units=H/FMath::Max(1.,Size.Z);
            Anchor->SetRelativeTransform(FTransform(Align*MeshFrame,Pivot,FVector(Units)));
            IronMID->SetScalarParameterValue(TEXT("ImpactFrame"),F-75.);
            IronMID->SetScalarParameterValue(TEXT("Retreat"),MetalRetreat);
        }
        const double Cool=3.3*FMath::Exp(-T*9.7);
        const double Warm=F>=108.?4.91*FMath::Exp(-(T-1.1)*8.1):0.;
        Reflect(Pose.Ground+Pose.Normal*H*.28,H*1.77,Power*(bTarget?.65:1.)*(Cool+Warm),Warm>.01);
    }
    else
    {
        const double Distance=FVector::Distance(WaterCenter,Origin);
        Reflect(WaterCenter-Origin,28.+Distance*.21,bTravelling?.84:0.);
    }
    Fluid.Send(Currents);
    Light.Send(Spray);
    Meshes->Plume.Send(Breakers);
}
