#include "JXWallConcert.h"
#include "JXGloveTracking.h"
#include "JXHandWindow.h"
#include "JXPalmLight.h"
#if WITH_EDITOR
#include "HAL/IConsoleManager.h"
static TAutoConsoleVariable<int32> CJXReviewGlove(TEXT("jx.ReviewGlove"),-1,
    TEXT("PIE lobby, rules and practice only. Preview 0 air, 1 thunder, 2 fire, 3 water. -1 restores the equipped glove."));
#endif
#include "MaterialShared.h"
#include "ProceduralMeshComponent.h"
#include "JXThunderGlove.h"
#include "JXFireGlove.h"
#include "JXCombatOptics.h"

#include "JXArmAnimInstance.h"
#include "JXRiftSelect.h"
#include "WristUI/JXWristUI.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "FistWave.h"
#include "GameFramework/PlayerController.h"
#include "HissBurst.h"
#include "InputCoreTypes.h"
#include "IXRTrackingSystem.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Math/RotationMatrix.h"
#include "NatureWater.h"
#include "JXWaterBolt.h"
#include "JXWaterShield.h"
#include "NatureArc.h"
#include "NiagaraSystem.h"
#include "VoidShieldComponent.h"

namespace
{
constexpr float PunchRecoverySeconds=.39f;
constexpr float GuardRadiusCm=165.f;
constexpr float GuardCentreBelowEyeCm=55.f;
constexpr float GuardReferenceFovDegrees=80.f;

float GuardViewScale(const APlayerController& Player)
{
    const float Fov=Player.PlayerCameraManager?Player.PlayerCameraManager->GetFOVAngle():GuardReferenceFovDegrees;
    return FMath::Clamp(FMath::Tan(FMath::DegreesToRadians(Fov*.5f)) /
        FMath::Tan(FMath::DegreesToRadians(GuardReferenceFovDegrees*.5f)),.55f,1.8f);
}

template<typename T>
T* AddPlayerViewMesh(AActor& Owner,FName Name,USceneComponent* Parent)
{
    T* Mesh=NewObject<T>(&Owner,Name,RF_Transient);
    Mesh->SetupAttachment(Parent);
    Mesh->SetMobility(EComponentMobility::Movable);
    Mesh->SetVisibility(false);
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetGenerateOverlapEvents(false);
    Mesh->SetCanEverAffectNavigation(false);
    Mesh->SetCastShadow(false);
    Owner.AddInstanceComponent(Mesh);
    Mesh->RegisterComponent();
    return Mesh;
}
}

void AJXWallConcert::PreparePlayerPresentation()
{
    if(GetNetMode()==NM_DedicatedServer) return;

    GloveTracking=MakeShared<FJXGloveTracking>();
#if PLATFORM_ANDROID
    XRFeedback=FSceneViewExtensions::NewExtension<FJXMobileFeedback>(*this);
#endif
    PlayerWaveClass=LoadClass<AFistWave>(nullptr,TEXT("/Game/BOSS/B2/HissExplosion/Fist/BP_FistWave.BP_FistWave_C"));
    PlayerImpactClass=LoadClass<AHissBurst>(nullptr,TEXT("/Game/BOSS/B2/HissExplosion/Fist/BP_FistImpact.BP_FistImpact_C"));
#if WITH_EDITOR
    // Prepare the two player post-process shaders before the first punch.
    // On-demand compilation during a shot can expose the engine's fallback grid.
    if(FApp::CanEverRender())
    {
        if(const AFistWave* WaveDefaults=PlayerWaveClass.GetDefaultObject(); WaveDefaults && WaveDefaults->OpticsMaterial)
            WaveDefaults->OpticsMaterial->EnsureIsComplete();
        if(const AHissBurst* ImpactDefaults=PlayerImpactClass.GetDefaultObject(); ImpactDefaults && ImpactDefaults->LensMaterial)
            ImpactDefaults->LensMaterial->EnsureIsComplete();
    }
#endif
    PlayerShieldFX=NewObject<UVoidShieldComponent>(this,TEXT("PlayerVoidShield"),RF_Transient);
    PlayerShieldFX->SetSphericalPresentation(GuardRadiusCm,GuardCentreBelowEyeCm);
    PlayerShieldFX->SetupAttachment(GetRootComponent());
    AddInstanceComponent(PlayerShieldFX);
    PlayerShieldFX->RegisterComponent();
    PlayerShieldFX->AddTickPrerequisiteActor(this);

    UMaterialInterface* AirWrap=LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/BOSS/B2/HissExplosion/Fist/MI_FistAirWrap.MI_FistAirWrap"));
    // The old glove lens separated RGB channels over the thumb and fingers.
    // Retain the moving outer veil and glints, with a shallow neutral refraction.
    if(UMaterialInstanceDynamic* Air=AirWrap?UMaterialInstanceDynamic::Create(AirWrap,this):nullptr)
    {
        Air->SetScalarParameterValue(TEXT("Dispersion"),0.f);
        Air->SetScalarParameterValue(TEXT("Bend"),.12f);
        Air->SetScalarParameterValue(TEXT("ClearanceCm"),1.75f);
        Air->SetScalarParameterValue(TEXT("FlowGlow"),1.65f);
        Air->SetScalarParameterValue(TEXT("FlowOpacity"),.86f);
        PlayerAirWrap=Air;
    }
    UStaticMesh* GlintMesh=LoadObject<UStaticMesh>(nullptr,
        TEXT("/Game/BOSS/B2/HissExplosion/Fist/SM_FistGlints/StaticMeshes/SM_FistGlints.SM_FistGlints"));
    UMaterialInterface* GlintMaterial=LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/BOSS/B2/HissExplosion/Fist/MI_FistGlints.MI_FistGlints"));
    USkeletalMesh* Arm=LoadObject<USkeletalMesh>(nullptr,
        TEXT("/Game/BetweenWorlds/PlayerArms/SK_JXArm.SK_JXArm"));
    if(!ensureMsgf(Arm,TEXT("Missing JX player arm mesh"))) return;
    UMaterialInterface* PalmArt=(!PLATFORM_ANDROID && (UsesGloveAim() || WITH_EDITOR)) ? LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/BetweenWorlds/Materials/M_JX_PalmLight.M_JX_PalmLight")) : nullptr;
    for(int32 Side=0;Side<2;++Side)
    {
        USkeletalMeshComponent* Hand=AddPlayerViewMesh<USkeletalMeshComponent>(*this,
            Side==0?TEXT("PlayerFistLeft"):TEXT("PlayerFistRight"),GetRootComponent());
        Hand->SetSkeletalMeshAsset(Arm);
        // Use the mesh's original skin and nail materials for all desktop poses.
        // Tracked hands still use the passthrough mask below.
        Hand->SetAnimInstanceClass(UJXArmAnimInstance::StaticClass());
        Hand->SetLightingChannels(true,true,false);
        Hand->SetBoundsScale(1.6f);
        Hand->AddTickPrerequisiteActor(this);
        PlayerHands[Side]=Hand;
        if(PalmArt)
        {
            auto* Light=AddPlayerViewMesh<UProceduralMeshComponent>(*this,
                Side?TEXT("PalmLightRight"):TEXT("PalmLightLeft"),GetRootComponent());
            Light->SetMaterial(0,PalmArt);
            Light->SetTranslucentSortPriority(JXHandWindow::LightPriority);
            PalmLight[Side]=Light;
        }
        if(UsesGloveAim())
        {
            auto* Mask=LoadObject<UMaterialInterface>(nullptr,
                TEXT("/Game/BetweenWorlds/Materials/M_JX_MobileRoom.M_JX_MobileRoom"));
            if(Mask && Mask->GetBlendMode()==BLEND_AlphaHoldout)
            {
                auto* Window=AddPlayerViewMesh<UProceduralMeshComponent>(*this,
                    Side==0?TEXT("LeftHandPassthrough"):TEXT("RightHandPassthrough"),GetRootComponent());
                Window->SetMaterial(0,Mask);
                Window->SetTranslucentSortPriority(JXHandWindow::ScenePriority);
                HandWindows[Side]=Window;
            }
#if PLATFORM_ANDROID
            // Use the authored skinned wrap, including its normals and UVs.
            // Only the translucent veil is drawn, never the recording skin.
            if(PlayerAirWrap && IsTranslucentBlendMode(PlayerAirWrap->GetBlendMode()))
            {
                for(int32 Slot=0;Slot<Hand->GetNumMaterials();++Slot) Hand->SetMaterial(Slot,PlayerAirWrap);
                Hand->SetTranslucentSortPriority(JXHandWindow::PanelPriority+1);
            }
#else
            // Other XR platforms keep the existing palm-sized preview.
            auto* Shell=LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Sphere.Sphere"));
            if(Shell && PlayerAirWrap && IsTranslucentBlendMode(PlayerAirWrap->GetBlendMode()))
            {
                auto* Air=AddPlayerViewMesh<UStaticMeshComponent>(*this,
                    Side==0?TEXT("LeftPalmAir"):TEXT("RightPalmAir"),GetRootComponent());
                Air->SetStaticMesh(Shell);
                Air->SetMaterial(0,PlayerAirWrap);
                Air->SetTranslucentSortPriority(JXHandWindow::PanelPriority+1);
                TrackedAir[Side]=Air;
            }
#endif
            UE_LOG(LogTemp,Display,TEXT("JX_HAND live only side=%d window=%d air=%d"),
                Side,HandWindows[Side]!=nullptr,PLATFORM_ANDROID?PlayerAirWrap!=nullptr:TrackedAir[Side]!=nullptr);
        }
        if(GlintMesh && GlintMaterial)
        {
            UStaticMeshComponent* Glints=AddPlayerViewMesh<UStaticMeshComponent>(*this,
                Side==0?TEXT("PlayerFistGlintsLeft"):TEXT("PlayerFistGlintsRight"),Hand);
            Glints->SetStaticMesh(GlintMesh);
            Glints->SetMaterial(0,GlintMaterial);
            Glints->SetBoundsScale(1.8f);
            PlayerGlints[Side]=Glints;
        }
    }
    UE_LOG(LogTemp,Display,TEXT("JX_PLAYER_VFX ready fists=2 wave=%s shield=%d impact=%s"),
        *GetNameSafe(PlayerWaveClass.Get()),PlayerShieldFX->HasPresentation(),*GetNameSafe(PlayerImpactClass.Get()));
}

bool AJXWallConcert::UsingThunder() const
{
    return ThunderGlove && ThunderGlove->bReady && CityCosmeticForStage()==ECityCosmetic::Thunder;
}

void AJXWallConcert::PrepareFireGloves()
{
    if(FireGlove || GetNetMode()==NM_DedicatedServer || !FApp::CanEverRender()) return;
    PresentedGlove=int32(ECityCosmetic::Fire);
    auto Effects=MakeShared<FJXFireGlove>();
    const AHissBurst* Defaults=PlayerImpactClass.GetDefaultObject();
    if(Effects->Initialize(*this,PlayerHands[0],PlayerHands[1],PlayerShieldFX,
        Defaults ? Defaults->LensMaterial.Get() : nullptr))
        FireGlove=Effects;
    else
        UE_LOG(LogTemp,Warning,TEXT("JX_FIRE incomplete assets, using standard glove"));
}

void AJXWallConcert::PrepareWaterGloves()
{
    if(GetNetMode()==NM_DedicatedServer || !FApp::CanEverRender()) return;
    PresentedGlove=int32(ECityCosmetic::Wind);
    const auto GuardClass=LoadClass<AJXWaterShield>(nullptr,
        TEXT("/Game/VFX/NatureTheory/WaterVeil/Gameplay/BP_JXWaterShield.BP_JXWaterShield_C"));
    const auto GloveClass=LoadClass<ANatureWater>(nullptr,
        TEXT("/Game/VFX/NatureTheory/WaterBolt/T5_1/BP_WaterOrb.BP_WaterOrb_C"));
    const auto* HandArt=GloveClass?GloveClass->GetDefaultObject<ANatureWater>():nullptr;
    const bool bHasOrb=HandArt && HandArt->LiquidMaterial && HandArt->FilmMaterial;
    WaterBoltClass=LoadClass<AJXWaterBolt>(nullptr,
        TEXT("/Game/VFX/NatureTheory/WaterBolt/T5_1/Gameplay/BP_JXWaterBolt.BP_JXWaterBolt_C"));
    if(!WaterBoltClass || !WaterBoltClass.GetDefaultObject()->HasArt())
    {
        WaterBoltClass=nullptr;
        UE_LOG(LogTemp,Warning,TEXT("JX_WATER missing T5.1 flight art"));
    }
    if(!bHasOrb) UE_LOG(LogTemp,Warning,TEXT("JX_WATER missing T5.1 held orb art"));
#if WITH_EDITOR
    // Finish just the water shaders while setting up the round. The very first
    // shot can finish before a newly edited shader is ready on a cold DDC.
    if(bHasOrb)
    {
        HandArt->LiquidMaterial->EnsureIsComplete();
        HandArt->FilmMaterial->EnsureIsComplete();
    }
    if(GuardClass)
    {
        const auto* Film=GuardClass->GetDefaultObject<AJXWaterShield>();
        if(Film->ShellMaterial) Film->ShellMaterial->EnsureIsComplete();
        if(Film->RippleMaterial) Film->RippleMaterial->EnsureIsComplete();
    }
    if(WaterBoltClass)
    {
        const auto* BoltArt=WaterBoltClass.GetDefaultObject();
        BoltArt->FilmMaterial->EnsureIsComplete();
        BoltArt->SprayMaterial->EnsureIsComplete();
        BoltArt->SplashMaterial->EnsureIsComplete();
        if(BoltArt->PressureMaterial) BoltArt->PressureMaterial->EnsureIsComplete();
    }
#endif
    FActorSpawnParameters Params;
    Params.Owner=this;
    Params.ObjectFlags=RF_Transient;
    Params.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    if(GuardClass)
    {
        if(AJXWaterShield* Shield=GetWorld()->SpawnActor<AJXWaterShield>(GuardClass,FTransform::Identity,Params))
        {
            // Both the desktop sheen and stereo film use an eye offset of one third of the radius.
            if(Shield->PrepareShield(AJXWaterShield::GameplayRadius,AJXWaterShield::GameplayRadius/3.f))
            {
                WaterShield=Shield;
                PlayerEffectActors.Add(Shield);
            }
            else Shield->Destroy();
        }
    }
    if(!WaterShield.IsValid()) UE_LOG(LogTemp,Warning,TEXT("JX_WATER missing shield art"));
    FActorSpawnParameters OrbParams=Params;
    OrbParams.bDeferConstruction=true;
    for(int32 Side=0;bHasOrb && Side<2;++Side)
    {
        ANatureWater* Water=GetWorld()->SpawnActor<ANatureWater>(GloveClass,FTransform::Identity,OrbParams);
        if(!Water) continue;
        // Disable the standalone demo before BeginPlay can tick or trace a landing.
        Water->bAutoGather=false;
        Water->FinishSpawning(FTransform::Identity);
        if(!Water->PrepareHeldOrb(Side))
        {
            Water->Destroy();
            continue;
        }
        WaterGloves[Side]=Water;
        PlayerEffectActors.Add(Water);
    }
    if(WaterBoltClass && WaterCasts.IsEmpty())
    {
        if(AJXWaterBolt* First=GetWorld()->SpawnActor<AJXWaterBolt>(WaterBoltClass,GetActorTransform(),Params))
        {
            if(First->PrepareDrawing()) WaterCasts.Add(First);
            else First->Destroy();
        }
    }
    UE_LOG(LogTemp,Display,TEXT("JX_WATER T5.1 orbs song=%d left=%d right=%d scale=%.3f hide=%.3f gather=%.3f"),
        Song,WaterGloves[0].IsValid(),WaterGloves[1].IsValid(),WaterGloveScale,WaterGloveHideSeconds,WaterGloveGatherSeconds);
}

bool AJXWallConcert::UsesGloveAim() const
{
#if PLATFORM_ANDROID
    return true;
#else
    return GEngine && GEngine->XRSystem.IsValid() && GEngine->XRSystem->IsHeadTrackingAllowedForWorld(*GetWorld());
#endif
}

FVector AJXWallConcert::GloveOrigin(int32 Side,const FVector& Fallback) const
{
    // The final held frame is the first frame of flight, including when the wrist flips.
    if(const auto* Orb=WaterGloves[Side].Get(); Orb && Orb->bHolding) return Orb->WaterCenter;
    if(GloveTracking && GloveTracking->HasHand(Side))
    {
        const FVector Palm=GloveTracking->FistCenter[Side];
        return FireGlove ? Palm-GloveTracking->Dorsal[Side]*(4.*GloveTracking->UnitsPerCm) : Palm;
    }
    if(FireGlove && PlayerHands[Side] && PlayerHands[Side]->IsVisible())
        return PlayerHands[Side]->GetComponentTransform().TransformPosition(FJXFireGlove::PalmOffset());
    return Fallback;
}

void AJXWallConcert::UpdatePlayerPresentation(const APlayerController& Player,float DeltaSeconds)
{
    const bool bPlaying=(State==EState::Playing||State==EState::Practice) && !WristCapturesInput();
    if(FireGlove) FireGlove->Tick(DeltaSeconds,State==EState::Paused);
    const bool bTrackedView = UsesGloveAim();
    FVector Eye;
    FRotator Look;
    Player.GetPlayerViewPoint(Eye,Look);
    bool bReview=false;
#if WITH_EDITOR
    if(GetWorld()->WorldType==EWorldType::PIE && !IsTitleShowing() &&
        (State==EState::Songs || State==EState::Rules || State==EState::Practice))
    {
        const int32 Style=FMath::Clamp(CJXReviewGlove.GetValueOnGameThread(),-1,3);
        if(ReviewStyle!=Style)
        {
            ReviewStyle=Style;
            RefreshWristGloves();
        }
        bReview=Style!=INDEX_NONE && State==EState::Songs;
    }
    else if(ReviewStyle!=INDEX_NONE)
    {
        ReviewStyle=INDEX_NONE;
        RefreshWristGloves();
    }
#endif
    const bool bInRound=bReview || bPlaying || (State==EState::Results && !WristCapturesInput());
    const bool bChartTouch=!bTrackedView && WristUI && WristUI->Press.Kind==AJXWristUI::EPress::Chart;
    const bool bPresent=!IsTitleShowing() && State!=EState::Loading && (State!=EState::ChartAuthor || bChartTouch);
    // Presentation is independent of input ownership. A menu may show charged
    // hands, but cannot advance a punch, issue an attack or raise the guard.
    const bool bDeck=WristUI && WristUI->bDeckOpen;
    const auto Style=VisibleHandCosmetic();
    const bool bWear=bPresent && (bInRound || bDeck || State==EState::CityRewards || (bTrackedView && State!=EState::ChartAuthor) ||
        (Style!=ECityCosmetic::Default && !bChartTouch));
    if(bPresent && PresentedGlove!=int32(Style)) RefreshWristGloves();
    // The PICO compositor supplies the real hand through a joint-shaped
    // alpha holdout. A transparent widget drawn later would paint over it.
    // Do not change ordering for the rift, live combat or strike drills.
    const bool bPanelHands=bTrackedView && bMobileCamera &&
        (WristCapturesInput() || State==EState::Custom || State==EState::Rules ||
         State==EState::CityRewards || State==EState::Paused || State==EState::Loading ||
         (PLATFORM_ANDROID && State==EState::ChartAuthor) ||
         State==EState::Results || State==EState::CityDefeated ||
         (State==EState::Practice && PracticePointer()));
    const bool bTrackArms=bTrackedView && (bPresent || bPanelHands);
    using EGesture=FJXGloveTracking::EGesture;
    // Legacy save slot 3 (Wind) is the blue Tide card. Slot 0 is the air fist.
    const EGesture Gesture=Style==ECityCosmetic::Wind ? EGesture::Throw :
        Style==ECityCosmetic::Fire ? EGesture::Push : EGesture::Punch;
    if(GloveTracking)
    {
        if(bTrackArms) GloveTracking->Update(this,Eye,Look,DeltaSeconds,Gesture);
        else GloveTracking->Reset();
        // Forward only pose edges. Leave the existing guard windows and consumption rules in charge.
        const bool bPose=bPlaying && GloveTracking->bRaised;
        if(bPose && !bGuardPoseRaised)
        {
            SetGuardPose(true);
            UE_LOG(LogTemp,Display,TEXT("JX_GUARD up element=%d"),int32(Style));
            bOwnsTrackedGuard=true;
        }
        else if(bPose && bOwnsTrackedGuard && !bGuard && CityHandPhase.IsValid() && IsBreachBossCombatOpen())
        {
            // Like a held desktop key, a pose can span the end of the hand phase.
            GuardAt(true,Playhead);
        }
        else if(!bPose && bOwnsTrackedGuard)
        {
            SetGuardPose(false);
            UE_LOG(LogTemp,Display,TEXT("JX_GUARD down element=%d"),int32(Style));
            bOwnsTrackedGuard=false;
        }
    }
    if(bTrackArms && GloveTracking)
    {
        const bool bCanAttack=bInRound && !bReview && !bGuardPoseRaised && !WristCapturesInput() &&
            !bResultsPointer && (State!=EState::Practice || PracticeAllowsPunch());
        for(int32 Side=0;Side<2;++Side)
        {
            if(!bCanAttack)
            {
                GloveTracking->ResetAttack(Side);
                continue;
            }
            if(GloveTracking->Attack(Side,Gesture,Eye,Look.Vector(),DeltaSeconds))
            {
                const bool Fired=FireFromHandInDirection(Look.Vector(),Side==0);
                if(Gesture==EGesture::Throw && PLATFORM_ANDROID)
                {
                    const ANatureWater* Orb=WaterGloves[Side].Get();
                    UE_LOG(LogTemp,Display,TEXT("JX_WATER reach hand=%d fired=%d preview=%d"),
                        Side,int32(Fired),int32(Orb && Orb->bHolding));
                    if(!Fired)GloveTracking->ResetAttack(Side);
                }
            }
        }
    }
    if(!ThunderGlove && Style==ECityCosmetic::Thunder)
    {
        ThunderGlove=MakeShared<FJXThunderGlove>();
        ThunderGlove->Initialize(*this);
    }
    const bool bThunder=bWear && Style==ECityCosmetic::Thunder && ThunderGlove && ThunderGlove->bReady;
    if(!bThunder && ThunderGlove && ThunderGlove->bActive)
    {
        if(State==EState::Paused) ThunderGlove->Suspend();
        else ThunderGlove->Reset();
    }
    // The desktop test may show a stance before the combat rules permit a block.
    const bool bVirtualDevice=FJXGloveTracking::IsVirtualDevice();
    const bool bDesktopSpaceHeld=(!bTrackedView || bVirtualDevice) && Player.IsLocalController() && Player.IsInputKeyDown(EKeys::SpaceBar);
    const bool bShowGuard=bPlaying && (bGuard || bDesktopSpaceHeld || bGuardPoseRaised);
    const float GuardScale=bTrackedView?1.f:GuardViewScale(Player);
    AJXWaterShield* Shield=WaterShield.Get();
    if(Shield) Shield->PresentShield(Eye,Look,bShowGuard,DeltaSeconds,State==EState::Paused);

    if(PlayerShieldFX)
    {
        PlayerShieldFX->SetPresentationView(Eye,Look);
        PlayerShieldFX->SetGuarding(bShowGuard && !bThunder && !Shield);
    }
    if(PlayerBraceAlpha<=0.f) GuardStance=FRotator(0.,Look.Yaw,0.);
    PlayerBraceAlpha=FMath::FInterpConstantTo(PlayerBraceAlpha,bShowGuard?1.f:0.f,DeltaSeconds,bShowGuard?6.8f:5.3f);
    const double Brace=FMath::SmoothStep(0.f,1.f,PlayerBraceAlpha);
    const double Time=GetWorld()->GetTimeSeconds();
    const double Dt=FMath::Clamp(double(DeltaSeconds),0.,.1);
    CombatBlend=FMath::FInterpConstantTo(CombatBlend,bInRound?1.:0.,Dt,3.8);
    const double Combat=FMath::SmoothStep(0.,1.,CombatBlend);
    WristBlend=FMath::FInterpConstantTo(WristBlend,WristCapturesInput()?1.:0.,Dt,4.5);
    const double Menu=FMath::SmoothStep(0.,1.,WristBlend);
    const auto Drive=[](double Seconds,double Start)
    {
        const double Out=FMath::SmoothStep(0.,.118,Seconds);
        const double Back=FMath::SmoothStep(.139,double(PunchRecoverySeconds),Seconds);
        return FMath::Lerp(Start,1.,Out)*(1.-Back);
    };
    for(int Side=0;Side<2;++Side)
    {
        // A repeated strike starts at the current extension, including during recovery.
        if(PlayerPunchAge[Side]==0.f) ArmStartExtension[Side]=ArmExtension[Side];
        ArmExtension[Side]=bInRound?Drive(PlayerPunchAge[Side],ArmStartExtension[Side]):0.;
    }
    int32 VisibleOrbs=0;
    for(int32 Side=0;Side<2;++Side)
    {
        const float Age=PlayerPunchAge[Side];
        if(bInRound) PlayerPunchAge[Side]=FMath::Min(Age+DeltaSeconds,PunchRecoverySeconds);
        ANatureWater* Water=WaterGloves[Side].Get();
        const bool bToss=Gesture==EGesture::Throw;
        const bool bPush=Gesture==EGesture::Push;
        const bool bTrackedHand=bTrackedView && GloveTracking && GloveTracking->HasHand(Side);
        const bool bShowHands=bPresent && !bTrackedView && WITH_EDITOR;
        if(auto* Light=PalmLight[Side].Get())
        {
            // Leave the fine palm markings visible over the real hand.
            const int32 Priority=bPanelHands?JXHandWindow::PanelPriority+1:JXHandWindow::LightPriority;
            if(Light->TranslucencySortPriority!=Priority)Light->SetTranslucentSortPriority(Priority);
            const bool Show=bWear && !Water && (bTrackedHand || bReview);
            if(Show && PalmStyle[Side]!=int32(Style))
            {
                PalmStyle[Side]=int32(Style);
                JXPalmLight::Build(*Light,PalmStyle[Side]);
                UE_LOG(LogTemp,Display,TEXT("JX_PALM side=%d style=%d tracked=%d"),Side,PalmStyle[Side],bTrackedHand);
            }
            Light->SetVisibility(Show);
        }
        if(auto* Window=HandWindows[Side].Get())
        {
            bool bCut=false;
            if(bMobileCamera && bTrackedHand)
            {
                TArray<FVector> Points;
                TArray<int32> Faces;
                const bool Create=Window->GetNumSections()==0;
                bCut=JXHandWindow::Build(GloveTracking->LiveJoints[Side],GloveTracking->UnitsPerCm,
                    Points,Create?&Faces:nullptr,GloveTracking->LiveRadii[Side]);
                if(bCut)
                {
                    Window->SetWorldTransform(FTransform(GloveTracking->Wrist[Side]));
                    if(Create) Window->CreateMeshSection(0,Points,Faces,{},{},{},{},false);
                    else Window->UpdateMeshSection(0,Points,{},{},{},{});
                    if(!Window->IsVisible()) UE_LOG(LogTemp,Verbose,TEXT("JX_HAND passthrough side=%d"),Side);
                }
            }
            const int32 Priority=bPanelHands?JXHandWindow::PanelPriority:JXHandWindow::ScenePriority;
            if(Window->TranslucencySortPriority!=Priority)
            {
                Window->SetTranslucentSortPriority(Priority);
                UE_LOG(LogTemp,Display,TEXT("JX_PANEL hand=%d state=%d priority=%d trackedMask=%d radii=%d"),
                    Side,int32(State),Priority,int32(bCut),GloveTracking?GloveTracking->LiveRadii[Side].Num():0);
            }
            Window->SetVisibility(bCut);
        }
        if(bThunder && bTrackedHand)
            ThunderGlove->SetHand(Side,GloveTracking->Wrist[Side],GloveTracking->Axis[Side],
                GloveTracking->FistCenter[Side],GloveTracking->UnitsPerCm);
        USkeletalMeshComponent* Hand=PlayerHands[Side];
        if(!Hand) continue;
        const bool bVisible=bPresent && (bTrackedHand || bShowHands) && (!bChartTouch || Side==1);
        // Hidden skin must not suppress the independent glints, smoke, flames or wrist UI.
        const bool bAir=bVisible && bWear && !bThunder && !Water && !FireGlove;
        const bool bVeil=PLATFORM_ANDROID && bAir && bTrackedHand && PlayerAirWrap &&
            IsTranslucentBlendMode(PlayerAirWrap->GetBlendMode()) && Hand->GetMaterial(0)==PlayerAirWrap.Get();
        Hand->SetVisibility((bShowHands && bVisible) || bVeil,false);
        if(auto* Glint=PlayerGlints[Side].Get())
        {
            Glint->SetVisibility(bAir);
            if(bTrackedView && Glint->TranslucencySortPriority!=JXHandWindow::PanelPriority+1)
                Glint->SetTranslucentSortPriority(JXHandWindow::PanelPriority+1);
        }
        if(auto* Air=TrackedAir[Side].Get())
        {
            if(bAir && bTrackedHand)
                Air->SetWorldTransform(FTransform(GloveTracking->Axis[Side].Rotation(),
                    GloveTracking->FistCenter[Side],FVector(.154,.12,.115)*GloveTracking->UnitsPerCm));
            Air->SetVisibility(bAir && bTrackedHand);
        }
        UMaterialInterface* Overlay=bAir && bShowHands?PlayerAirWrap.Get():nullptr;
        if(Hand->GetOverlayMaterial()!=Overlay) Hand->SetOverlayMaterial(Overlay);
        if(!bVisible)
        {
            if(Water) Water->PresentHeldOrb(false,Eye,0.f,0.f,0.f);
            if(FireGlove) FireGlove->PresentHand(Side,Eye,Age,0.f,false);
            continue;
        }

        const double Sign=Side?1.:-1.;
        const double Punch=ArmExtension[Side]*(1.-Brace);
        const double Other=ArmExtension[1-Side]*(1.-Brace)*(1.-Punch);
        const double Scale=bTrackedHand?GloveTracking->UnitsPerCm:1.;
        const FQuat Pose=bThunder?FQuat::Slerp(Look.Quaternion(),GuardStance.Quaternion(),Brace):Look.Quaternion();
        const double Breath=FMath::Sin(Time*2.28+.24*Sign);
        const double Sway=FMath::Sin(Time*1.51+.68*Sign);
        const double Arc=4.*Punch*(1.-Punch);
        auto* Anim=Cast<UJXArmAnimInstance>(Hand->GetAnimInstance());
        // Continue on the previous arc at the instant of a retrigger. Fade the
        // elbow's outward return path into the new drive over the next 80 ms.
        const double Recovery=Anim?FMath::SmoothStep(0.,1.,Anim->RecoveryArc):0.;
        if(Anim) Anim->RecoveryArc=FMath::FInterpConstantTo(Anim->RecoveryArc,
            Age>.139f && Age<.32f?1.:0.,Dt,12.5);
        const FVector Low(35.-Sign*1.4,Sign*19.,-18.5-Sign*.92);
        const FVector Ready(35.5-Sign*.85,Sign*16.1,-9.9-Sign*.50);
        FVector Idle=FMath::Lerp(Low,Ready,Combat)+FVector(.20*Breath,Sign*.23*Sway,.38*Breath);
        if(bToss) Idle+=FVector(0.,Sign*7.,-8.5*Combat);
        if(bPush) Idle+=FVector(-2.,Sign*2.6,-3.8);
        Idle+=FVector(-2.3,Sign*1.1,2.6)*Other;
        if(Anim && !bTrackedView)
        {
            // Keep the lower row of buttons clear and the watch inside a wide PIE view.
            const bool ReadingScore=State==EState::Results && WristUI && WristUI->bShowingResults &&
                !WristUI->bScoreDismissed && !WristUI->bSettingsOpen;
            const double Height=ReadingScore?-13.:State==EState::Custom?-12.6:State==EState::Rules?-8.:
                (State==EState::Songs && !Side?3.5:0.);
            Anim->ReadingHeight=FMath::Lerp(Anim->ReadingHeight,Height,1.-FMath::Exp(-Dt*11.));
            Idle.Z+=Anim->ReadingHeight;
        }
        const FVector Extended=bToss?FVector(47.,Sign*9.,-8.):
            bPush?FVector(48.,Sign*11.8,-9.8):FVector(46.5,Sign*8.6,-5.6);
        const FVector Raised(FMath::Clamp((Side?41.:39.)/GuardScale,26.,37.),Sign*12.1,Side?-5.2:-4.4);
        FVector Strike=FMath::Lerp(Idle,Extended,Punch);
        Strike+=FVector(0.,Sign*FMath::Lerp(.45,1.75,Recovery),FMath::Lerp(.95,-1.9,Recovery))*Arc;
        if(bToss) Strike+=FVector(-1.8,Sign*1.4,-3.2)*Arc;
        FVector Wrist=Eye+Pose.RotateVector(FMath::Lerp(Strike,Raised,Brace));
        double Pinch=0.;
        const double Tighten=FMath::SmoothStep(0.,.054,double(Age))*(1.-FMath::SmoothStep(.21,.38,double(Age)));
        double Grip=FMath::Lerp(.16,.948,Combat)+.018*Breath;
        Grip=FMath::Lerp(Grip,1.,FMath::Max(Brace,Tighten));
        if(bPush || bToss)
        {
            const double Open=bPush?.055:FMath::Lerp(.31,.045,Tighten);
            Grip=FMath::Lerp(Open,1.,Brace);
        }
        FTransform DialFrame;
        const bool bWrist=!bTrackedHand && WristUI && WristUI->DesktopArm(Side,DialFrame,Pinch);
        if(bWrist) ArmMenuFrame[Side]=DialFrame;
        const double ReachMenu=!bTrackedHand && ArmMenuFrame[Side].IsSet()?Menu:0.;
        if(Menu<=0.) ArmMenuFrame[Side].Reset();
        if(ReachMenu>0.)
        {
            Wrist=FMath::Lerp(Wrist,ArmMenuFrame[Side]->GetLocation(),ReachMenu);
            Grip=FMath::Lerp(Grip,.085,ReachMenu);
        }
        if(bTrackedHand)
        {
            DesktopHandTurn[Side].Reset();
            Wrist=GloveTracking->Wrist[Side];
            if(GloveTracking->Grip[Side]>=0.) Grip=GloveTracking->Grip[Side];
            Pinch=GloveTracking->Pinch[Side];
        }
        double Point=0.,ReachWeight=0.;
        FQuat ContactTurn=FQuat::Identity;
        if(!bTrackedView)
        {
            FVector Goal=Wrist;
            double Flex=Grip;
            if(WristUI)ReachWeight=WristUI->ReachPose(Side,Eye,Pose,Goal,ContactTurn,Flex,Point);
            if(ReachWeight==0. && Side==1 && State==EState::Songs && RiftSelect && !WristCapturesInput())
                ReachWeight=RiftSelect->TurnHand(Eye,Pose,Goal,ContactTurn,Flex);
            Wrist=FMath::Lerp(Wrist,Goal,ReachWeight);
            Grip=FMath::Lerp(Grip,Flex,ReachWeight);
            Pinch*=1.-ReachWeight;
        }
        ArmGrip[Side]=FMath::Lerp(ArmGrip[Side],Grip,1.-FMath::Exp(-Dt*(Grip>ArmGrip[Side]?56.:22.)));

        // Solve two fixed-length segments from wrist to shoulder with an outward elbow pole.
        // The lead shoulder follows through on contact. No scale animation on the arm.
        const double MeshScale=bTrackedHand?Scale:1.12;
        const FVector Anchor=bTrackedHand?FVector(-4.,Sign*18.,-19.):
            FVector(-10.+4.5*Punch,Sign*(18.-2.*Punch),-20.5+3.*Punch);
        const double Length=24.49*MeshScale;
        FVector Shoulder=Eye+Pose.RotateVector(Anchor*Scale);
        const FVector ReachVector=Wrist-Shoulder;
        // Ease the shoulder forward over the last few centimetres. A hard
        // extension limit makes the elbow snap when crossing full reach.
        const double Extra=ReachVector.Size()-2.*Length;
        const double Soft=2.5*MeshScale;
        Shoulder+=ReachVector.GetSafeNormal()*(.5*(Extra+FMath::Sqrt(Extra*Extra+Soft*Soft)));
        const FVector Span=Wrist-Shoulder;
        FVector Pole=Pose.RotateVector(FVector(-.12,Sign*.49,-1.));
        if(bWrist && !Side && WristUI->bArmPanel && WristUI->bSettingsOpen && !WristUI->bDeckOpen)
        {
            // Look at the watch across the body in the desktop simulation.
            // The tracked arm always uses its physical wrist and normal IK.
            Pole=FMath::Lerp(Pole,Pose.RotateVector(FVector(.86,-.92,-.32)),ReachMenu);
        }
        if(ReachWeight>0. && Side==1 && WristUI)
        {
            // Cross-body presses need the elbow out to the side. A downward
            // pole here would force the wrist to fold back over the arm.
            const bool Watch=WristUI->Press.Kind==AJXWristUI::EPress::Dial;
            const FVector Out=Pose.RotateVector(FVector(.04,1.,Watch?.04:-.42));
            Pole=FMath::Lerp(Pole,Out,Point);
        }
        const FVector Bend=FVector::VectorPlaneProject(Pole,Span.GetSafeNormal()).GetSafeNormal();
        FVector Elbow=(Shoulder+Wrist)*.5+Bend*FMath::Sqrt(FMath::Max(0.,Length*Length-Span.SizeSquared()*.25));
        if(!bTrackedHand && bInRound && bThunder)
            Elbow=Wrist+FMath::Lerp(Elbow-Wrist,-FVector::UpVector*Length,Brace).GetSafeNormal()*Length;
        const FVector Axis=(Wrist-Elbow).GetSafeNormal(UE_SMALL_NUMBER,Pose.GetForwardVector());
        PlayerForearmAxis[Side]=Axis;
        const FVector Relax=Pose.RotateVector(FVector(.79,-Sign*.32,.5+Combat*.12));
        const FVector DriveAxis=FMath::Lerp(Axis,Pose.RotateVector(FVector(.91,-Sign*.23,.44)),.48).GetSafeNormal();
        const FVector Block=Pose.RotateVector(FVector(.26,-Sign*.23,.94));
        const FVector Fingers=FMath::Lerp(Relax,DriveAxis,Punch);
        const FVector Back=FMath::Lerp(FVector(-.46,Sign*(.38-.39*Combat),.91),FVector(-.28,-Sign*.22,1.),Punch);
        FQuat Rotation=FRotationMatrix::MakeFromYZ(Fingers,Pose.RotateVector(Back)).ToQuat();
        if(bPush)
        {
            // Extend with fingers up and the palm normal facing the target.
            const FVector Tips(.38-.19*Punch,-Sign*.19,1.);
            Rotation=Pose*FRotationMatrix::MakeFromYZ(Tips,FVector(-1.,Sign*.23,.18)).ToQuat();
        }
        if(bToss)
        {
            // Roll from a loose cup to an open follow-through on the throwing side.
            const FQuat Cup=FRotationMatrix::MakeFromYZ(FVector(1.,-Sign*.31,.14),
                FVector(0.,Sign*.2,-1.)).ToQuat();
            const FQuat Release=FRotationMatrix::MakeFromYZ(FVector(.88,-Sign*.48,.41),
                FVector(-.44,Sign*.7,.86)).ToQuat();
            Rotation=Pose*FQuat::Slerp(Cup,Release,Punch);
        }
        const FQuat GuardRotation=FRotationMatrix::MakeFromYZ(Block,Pose.RotateVector(FVector(-.37,Sign*.92,.56))).ToQuat();
        Rotation=FQuat::Slerp(Rotation,GuardRotation,Brace);
        if(ReachMenu>0.)
            Rotation=FQuat::Slerp(Rotation,ArmMenuFrame[Side]->GetRotation()*FRotator(0,-90,0).Quaternion(),ReachMenu);
        if(bTrackedHand)
        {
            const FVector Normal=GloveTracking->Dorsal[Side].IsNearlyZero()?Pose.RotateVector(Back):GloveTracking->Dorsal[Side];
            Rotation=FRotationMatrix::MakeFromYZ(GloveTracking->Axis[Side],Normal).ToQuat();
        }
        else
        {
            Rotation=FQuat::Slerp(Rotation,ContactTurn,ReachWeight);
            // Limit roll in view space. Fast head turns must never leave a hand behind.
            const FQuat Local=Pose.Inverse()*Rotation;
            if(DesktopHandTurn[Side].IsSet())
            {
                const FQuat Last=*DesktopHandTurn[Side];
                const double Angle=Last.AngularDistance(Local);
                const double Step=FMath::DegreesToRadians(bToss && Punch>0.?980.:570.)*Dt;
                if(Angle>Step) Rotation=Pose*FQuat::Slerp(Last,Local,Step/Angle);
            }
            DesktopHandTurn[Side]=Pose.Inverse()*Rotation;
            // Correct excess flexion without adding twist about the forearm.
            const FQuat Align=FQuat::FindBetweenNormals(Rotation.GetRightVector(),Axis);
            const double BendAngle=Align.GetAngle();
            const double FreeBend=bPush?78.:bToss?42.:16.-8.*Punch;
            const double Limit=FMath::DegreesToRadians(FMath::Lerp(FMath::Lerp(FreeBend,30.,ReachMenu),55.,ReachWeight));
            if(BendAngle>Limit)
                Rotation=FQuat::Slerp(FQuat::Identity,Align,1.-Limit/BendAngle)*Rotation;
        }
        const FTransform Transform(Rotation,Wrist,FVector(Sign*MeshScale,MeshScale,MeshScale));
        Hand->SetWorldTransform(Transform);
        if(auto* Light=PalmLight[Side].Get();Light && Light->IsVisible())
        {
            const FQuat Facing=FRotationMatrix::MakeFromXZ(Rotation.GetRightVector(),Rotation.GetUpVector()).ToQuat();
            // Origin of the recording mesh sits above the centreline. XR uses
            // the real wrist and scales the wrap by the player's metacarpals.
            FVector Base=Wrist-Rotation.GetUpVector()*1.55;
            FVector Fit(Scale);
            if(bTrackedHand)
            {
                Base=Wrist;
                const auto& J=GloveTracking->LiveJoints[Side];
                const double PalmLength=FVector::Distance(Wrist,J[int32(EHandKeypoint::MiddleProximal)]);
                const double Width=FVector::Distance(J[int32(EHandKeypoint::IndexProximal)],J[int32(EHandKeypoint::LittleProximal)]);
                Fit.X=FMath::Clamp(PalmLength/8.5,.78*Scale,1.20*Scale);
                Fit.Y=Fit.Z=FMath::Clamp(Width/5.9,.80*Scale,1.18*Scale);
            }
            Light->SetWorldTransform(FTransform(Facing,Base,Fit));
        }
        if(Side==1 && Point>=.999 && ReachWeight>=.999 && WristUI && !WristUI->Press.Sent)
        {
            const double Miss=FVector::Dist(Transform.TransformPosition(AJXWristUI::IndexPad()),WristUI->Press.Pad);
            if(Miss<.6 && !WristUI->Press.Reached)
            {
                WristUI->Press.Reached=true;
                UE_LOG(LogTemp,Verbose,TEXT("JX_TOUCH aligned %.2f cm"),Miss);
            }
        }
        if(Anim)
        {
            auto& Target=Anim->Target;
            const FVector ToElbow=Transform.InverseTransformVector(-Axis).GetSafeNormal();
            Target.Forearm=FQuat::FindBetweenNormals(-FVector::RightVector,ToElbow);
            const FVector ToShoulder=Transform.InverseTransformVector(Shoulder-Elbow).GetSafeNormal(UE_SMALL_NUMBER,ToElbow);
            Target.Upper=FQuat::FindBetweenVectors(Target.Forearm.RotateVector(FVector(6.23,-23.68,1.17)),ToShoulder)*Target.Forearm;
            // Mirror the local bone rotation before composing it with the hand.
            // UI runs before animation evaluation and needs this frame's pose.
            const FQuat Q=Target.Forearm;
            const FQuat Bone=Side?Q:FQuat(Q.X,-Q.Y,-Q.Z,Q.W);
            PlayerForearmFrames[Side]=FTransform(Rotation*Bone,Wrist,Transform.GetScale3D());
            Target.Grip=ArmGrip[Side];
            Target.Pinch=Pinch;
            Target.Point=Point;
        }
        if(FireGlove) FireGlove->PresentHand(Side,Eye,bInRound?Age:1.f,float(Brace),bWear);
        if(!bTrackedHand && bThunder)
        {
            const FVector Center=Transform.TransformPosition(FVector(0.,6.615,-1.5));
            ThunderGlove->SetHand(Side,Wrist,Axis,Center);
        }
        if(Water)
        {
            // Only the casting hand empties. The shield and wrist controls own the pose
            // until lowered. A real hand can cradle an orb without throwing it in the lobby.
            // Test each actual palm independently, also while the rack is open.
            const bool bCup=bTrackedHand ? GloveTracking->IsCradling(Side) :
                (!PLATFORM_ANDROID && ReachMenu<.05 && ReachWeight<.05 && Punch<.45);
            const bool bHold=bWear && bCup && !bShowGuard && Brace<.1 && (bTrackedHand || State!=EState::Rules) &&
                (PLATFORM_ANDROID || !bDeck || (bTrackedHand && Side==(WristUI->Held>=0?WristUI->GripSide:1))) &&
                (!bInRound || Age>=WaterGloveHideSeconds);
            const FVector Up=bTrackedHand?FVector::UpVector:Pose.GetUpVector();
            const FVector Lift=(Up*2.-Rotation.GetUpVector()).GetSafeNormal();
            const FVector Palm=bTrackedHand?GloveTracking->FistCenter[Side]:
                Transform.TransformPosition(FVector(0.,6.6,-1.5));
            const double Radius=WaterGloveScale*12.*Scale;
            const FVector Center=Palm+Rotation.GetRightVector()*(4.*Scale)+Lift*(Radius+7.4*Scale);
            if(bHold) VisibleOrbs|=1<<Side;
            Water->PresentHeldOrb(bHold,Center,float(Radius),DeltaSeconds,WaterGloveGatherSeconds);
        }
    }
    if(PLATFORM_ANDROID && !bLoggedBothOrbs && VisibleOrbs==3)
    {
        UE_LOG(LogTemp,Display,TEXT("JX_WATER both tracked orbs visible"));
        bLoggedBothOrbs=true;
    }
    if(!WaterGloves[0].IsValid())bLoggedBothOrbs=false;
    if(bThunder) ThunderGlove->BeginFrame(Eye,Look,bShowGuard,Eye-FVector::UpVector*GuardCentreBelowEyeCm,GuardRadiusCm);
}

AJXWallConcert::ECityCosmetic AJXWallConcert::VisibleHandCosmetic() const
{
#if WITH_EDITOR
    if(ReviewStyle!=INDEX_NONE) return ECityCosmetic(ReviewStyle);
#endif
    // In the lobby there need not be a selected or even a loaded song.
    if(State==EState::CityRewards || State==EState::Songs || State==EState::Rules ||
       State==EState::Custom || (WristUI && WristUI->bDeckOpen))
        return IsCityCosmeticUnlocked(CityRewards.Equipped)?CityRewards.Equipped:ECityCosmetic::Default;
    return CityCosmeticForStage();
}

// Swap the wearable appearance without clearing gameplay shots, changing the
// audio clock, or resetting punch, tracking or guard state.
void AJXWallConcert::RefreshWristGloves()
{
    const auto Style=VisibleHandCosmetic();
    PresentedGlove=int32(Style);
    if(FireGlove)
    {
        FireGlove->Reset();
        FireGlove.Reset();
    }
    if(ThunderGlove)ThunderGlove->Reset();
    if(auto* Shield=WaterShield.Get()) Shield->Destroy();
    WaterShield.Reset();
    for(auto& Hand:WaterGloves)
    {
        if(auto* Water=Hand.Get()) Water->Destroy();
        Hand.Reset();
    }
    PlayerEffectActors.RemoveAll([](const TWeakObjectPtr<AActor>& Actor){return !Actor.IsValid();});
    WaterBoltClass=nullptr;
    if(Style==ECityCosmetic::Wind)PrepareWaterGloves();
    if(Style==ECityCosmetic::Fire)PrepareFireGloves();
    UE_LOG(LogTemp,Display,TEXT("JX_GLOVE visual style=%d deck=%d"),PresentedGlove,int(WristUI && WristUI->bDeckOpen));
}

void AJXWallConcert::ResetPlayerPresentation()
{
    PresentedGlove=INDEX_NONE;
    if(FireGlove)
    {
        FireGlove->Reset();
        FireGlove.Reset();
    }
    if(ThunderGlove) ThunderGlove->Reset();
    if(GloveTracking) GloveTracking->Reset();
    if(bOwnsTrackedGuard)
    {
        SetGuardPose(false);
        bOwnsTrackedGuard=false;
    }
    for(TWeakObjectPtr<AActor>& Effect:PlayerEffectActors)
        if(AActor* Actor=Effect.Get()) Actor->Destroy();
    PlayerEffectActors.Reset();
    WaterShield.Reset();
    for(auto& Water:WaterGloves) Water.Reset();
    for(auto& Slot:WaterCasts)
        if(AJXWaterBolt* Tide=Slot.Get()) Tide->Destroy();
    WaterCasts.Reset();
    WaterBoltClass=nullptr;
    PlayerPunchAge[0]=PlayerPunchAge[1]=1.f;
    PlayerBraceAlpha=0.f;
    if(PlayerShieldFX) PlayerShieldFX->SetGuarding(false);
    for(auto& Window:HandWindows) if(Window) Window->SetVisibility(false);
    for(auto& Air:TrackedAir) if(Air) Air->SetVisibility(false);
    for(auto& Light:PalmLight) if(Light) Light->SetVisibility(false);
    for(USkeletalMeshComponent* Hand:PlayerHands)
        if(Hand) Hand->SetVisibility(false,true);
    ArmExtension[0]=ArmExtension[1]=0.;
    for(auto& Turn:DesktopHandTurn)Turn.Reset();
}

AJXWaterBolt* AJXWallConcert::LaunchWaterCast(const FVector& From,const FVector& Direction,int32 Hand)
{
    if(!WaterBoltClass) return nullptr;
    const FVector Palm=GloveOrigin(Hand,From);
    // A shot slot may be reused while its release rings and contact spray are still fading.
    for(const auto& Slot:WaterCasts)
        if(AJXWaterBolt* Tide=Slot.Get(); Tide && Tide->IsWaterIdle() && Tide->BeginCast(From,Direction,Palm,Hand))
            return Tide;
    FActorSpawnParameters Params;
    Params.Owner=this;
    Params.ObjectFlags=RF_Transient;
    Params.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AJXWaterBolt* Tide=GetWorld()->SpawnActor<AJXWaterBolt>(WaterBoltClass,FTransform(From),Params);
    if(!Tide)return nullptr;
    if(!Tide->BeginCast(From,Direction,Palm,Hand))
    {
        Tide->Destroy();
        return nullptr;
    }
    WaterCasts.Add(Tide);
    return Tide;
}

void AJXWallConcert::PresentWaterCasts(float DeltaSeconds)
{
    const bool bPaused=State==EState::Paused;
    if(!bPaused)
        for(int32 I=0;I<WaterCasts.Num();++I)
            if(AJXWaterBolt* Tide=WaterCasts[I].Get(); Tide && Tide->bSplashing)
                Tide->ResolveOverlap(WaterCasts);
    for(const auto& Slot:WaterCasts)
        if(AJXWaterBolt* Tide=Slot.Get()) Tide->PresentCast(DeltaSeconds,bPaused);
}

void AJXWallConcert::SpawnPlayerFlight(FOutgoingShot& Shot,const FVector& Direction)
{
    Shot.FlightVisual.Reset();
    const FVector From=GloveOrigin(Shot.Hand,Shot.From);
    Shot.VisualOffset=From-Shot.From;
    Shot.WaterFlight=LaunchWaterCast(From,Direction,Shot.Hand);
    Shot.bThunderFlight=UsingThunder();
    if(FireGlove)
    {
        FireGlove->Launch(Shot.Order,From,(Shot.To-From)/Shot.Duration);
        return;
    }
    if(Shot.WaterFlight.IsValid()) return;
    if(Shot.bThunderFlight)
    {
        ThunderGlove->Launch(Shot.Order,Shot.Hand,From);
        return;
    }
    if(!PlayerWaveClass) return;
    FActorSpawnParameters Params;
    Params.Owner=this;
    Params.ObjectFlags=RF_Transient;
    Params.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    if(AFistWave* WaveVisual=GetWorld()->SpawnActor<AFistWave>(PlayerWaveClass,From,Direction.Rotation(),Params))
    {
        WaveVisual->BeginDrivenFlight(Direction);
        Shot.FlightVisual=WaveVisual;
        PlayerEffectActors.RemoveAllSwap([](const TWeakObjectPtr<AActor>& Item){return !Item.IsValid();});
        PlayerEffectActors.Add(WaveVisual);
        UE_LOG(LogTemp,Verbose,TEXT("JX_PLAYER_VFX flight run=%u hand=%d time=%.6f"),PlaybackRun,Shot.Hand,Shot.Spawn);
    }
}

bool AJXWallConcert::PlayPlayerBossImpact(const FVector& Point,const FVector& Direction)
{
    const FVector Forward=Direction.GetSafeNormal();
    const double Scale = CityHandPhase.IsValid() ? 1.52 : .76;
    const FTransform At((-Forward).Rotation(),Point-Forward*2.,FVector(Scale));
    if(!SpawnPlayerImpact(At,false)) return false;
    UE_LOG(LogTemp,Verbose,TEXT("JX_PLAYER_VFX impact run=%u time=%.6f scale=%.2f"),PlaybackRun,ShotImpactTime,Scale);
    return true;
}

void AJXWallConcert::PlayPlayerSmallEnemyImpact(const FVector& Point,const FVector& Direction,int32 Hand,bool bFirstOfPair)
{
    if(FireGlove)
    {
        FireGlove->Impact(Point,bFirstOfPair?.115f:.19f,Hand);
        return;
    }
    if(WaterBoltClass)
    {
        // Hands, eyes and chairs share a contact without a travelling shot.
        FVector Eye,Look;
        const FVector Reach=ViewGuard(Eye,Look);
        const FVector From=GloveOrigin(Hand,Reach);
        if(AJXWaterBolt* Tide=LaunchWaterCast(From,Direction,Hand))
        {
            // Scale after clamping so nearby enemies also shrink.
            constexpr double SmallEnemyScale=.48;
            const double Radius=SmallEnemyScale*FMath::Clamp(FVector::Distance(Eye,Point)*.085,25.,425.);
            Tide->SplashAtSmallEnemy(Point,-Direction,float(Radius));
            UE_LOG(LogTemp,Verbose,TEXT("JX_WATER small song=%d hand=%d first=%d at=%s"),Song,Hand,bFirstOfPair,*Point.ToString());
            return;
        }
    }
    const double Scale = bFirstOfPair ? .104 : .184;
    const FTransform At((-Direction).Rotation(),Point,FVector(Scale));
    if(UsingThunder()) ThunderGlove->TraceContact(Hand,Point);
    if(SpawnPlayerImpact(At,true))
        UE_LOG(LogTemp,Verbose,TEXT("JX_PLAYER_VFX smallEnemyImpact run=%u song=%d hand=%d time=%.6f first=%d point=%s scale=%.3f"),
            PlaybackRun,Song,Hand,Playhead,bFirstOfPair,*Point.ToString(),Scale);
}

bool AJXWallConcert::SpawnPlayerImpact(const FTransform& At,bool bSmallEnemy)
{
    if(UsingThunder())
    {
        // Keep AHissBurst's authored radius and every caller's original world scale.
        const AHissBurst* Defaults=PlayerImpactClass?PlayerImpactClass->GetDefaultObject<AHissBurst>():GetDefault<AHissBurst>();
        const float Radius=FMath::Max(10.f,Defaults->Radius);
        ThunderGlove->Impact(At,Radius*At.GetScale3D().GetAbsMax(),bSmallEnemy);
        return true;
    }
    if(!PlayerImpactClass) return false;
    AHissBurst* Burst=GetWorld()->SpawnActorDeferred<AHissBurst>(PlayerImpactClass,At,this,nullptr,
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if(!Burst) return false;
    Burst->Loop=false;
    if(bSmallEnemy)
    {
        // Small targets stop close to the view. Keep the burst short and the next countdown readable.
        Burst->Duration=.42f;
        Burst->PeakHold=0.f;
        Burst->Flash*=.20f;
        Burst->Distortion*=.40f;
        Burst->Dispersion*=.50f;
        Burst->DebrisCount=FMath::Min(Burst->DebrisCount,18);
    }
    Burst->SetActorEnableCollision(false);
    UGameplayStatics::FinishSpawningActor(Burst,At);
    Burst->SetLifeSpan(Burst->Duration+Burst->PeakHold+.15f);
    PlayerEffectActors.RemoveAllSwap([](const TWeakObjectPtr<AActor>& Item){return !Item.IsValid();});
    PlayerEffectActors.Add(Burst);
    return true;
}

bool AJXWallConcert::HasRaisedPlayerShield() const
{
    if(const AJXWaterShield* Shield=WaterShield.Get())
        return Shield->IsRaisedWithoutCollision() && (!PlayerShieldFX || !PlayerShieldFX->IsGuarding());
    return PlayerShieldFX && PlayerShieldFX->HasPresentation() && PlayerShieldFX->IsGuarding() &&
        PlayerShieldFX->GetCollisionEnabled()==ECollisionEnabled::NoCollision;
}

bool AJXWallConcert::PlayPlayerGuardContact(const FVector& Point)
{
    if(AJXWaterShield* Shield=WaterShield.Get())
    {
        // A timestamped press can score before this frame's hand presentation.
        if(const auto* Player=GetWorld()->GetFirstPlayerController())
        {
            FVector Eye;
            FRotator Look;
            Player->GetPlayerViewPoint(Eye,Look);
            Shield->PresentShield(Eye,Look,bGuard,0.f);
        }
        return Shield->Absorb(Point);
    }
    if(UsingThunder())
    {
        ThunderGlove->Absorb(Point);
        return true;
    }
    if(!PlayerShieldFX || !PlayerShieldFX->HasPresentation()) return false;
    PlayerShieldFX->Absorb(Point);
    return true;
}
