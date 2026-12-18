#include "JXWallConcert.h"
#include "JXGloveTracking.h"
#include "JXHandWindow.h"
#include "JXPalmLight.h"
#if WITH_EDITOR
#include "HAL/IConsoleManager.h"
static TAutoConsoleVariable<int32> CJXReviewGlove(TEXT("jx.ReviewGlove"),-1,
    TEXT("PIE only. Preview 0 air, 1 thunder, 2 fire, 3 water. -1 restores the equipped glove."));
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
#include "JXTidalEffect.h"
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
    UMaterialInterface* PalmArt=(UsesGloveAim() || WITH_EDITOR) ? LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/BetweenWorlds/Materials/M_JX_PalmLight.M_JX_PalmLight")) : nullptr;
    for(int32 Side=0;Side<2;++Side)
    {
        USkeletalMeshComponent* Hand=AddPlayerViewMesh<USkeletalMeshComponent>(*this,
            Side==0?TEXT("PlayerFistLeft"):TEXT("PlayerFistRight"),GetRootComponent());
        Hand->SetSkeletalMeshAsset(Arm);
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
            Light->SetTranslucentSortPriority(6);
            PalmLight[Side]=Light;
        }
        if(UsesGloveAim())
        {
            // Fire samples knuckle sockets even when the desktop skin is invisible.
            Hand->VisibilityBasedAnimTickOption=EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
            auto* Mask=LoadObject<UMaterialInterface>(nullptr,
                TEXT("/Game/BetweenWorlds/Materials/M_JX_MobileRoom.M_JX_MobileRoom"));
            if(Mask && Mask->GetBlendMode()==BLEND_AlphaHoldout)
            {
                auto* Window=AddPlayerViewMesh<UProceduralMeshComponent>(*this,
                    Side==0?TEXT("LeftHandPassthrough"):TEXT("RightHandPassthrough"),GetRootComponent());
                Window->SetMaterial(0,Mask);
                Window->SetTranslucentSortPriority(-10); // after the lens, before the glove
                HandWindows[Side]=Window;
            }
            // Keep the original moving air veil on a palm-sized surface without rendering arm skin.
            auto* Shell=LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Sphere.Sphere"));
            if(Shell && PlayerAirWrap && IsTranslucentBlendMode(PlayerAirWrap->GetBlendMode()))
            {
                auto* Air=AddPlayerViewMesh<UStaticMeshComponent>(*this,
                    Side==0?TEXT("LeftPalmAir"):TEXT("RightPalmAir"),GetRootComponent());
                Air->SetStaticMesh(Shell);
                Air->SetMaterial(0,PlayerAirWrap);
                TrackedAir[Side]=Air;
            }
            UE_LOG(LogTemp,Display,TEXT("JX_HAND live only side=%d window=%d air=%d"),
                Side,HandWindows[Side]!=nullptr,TrackedAir[Side]!=nullptr);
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
    auto Effects=MakeShared<FJXFireGlove>();
    if(Effects->Initialize(*this,PlayerHands[0],PlayerHands[1],PlayerShieldFX))
        FireGlove=Effects;
    else
        UE_LOG(LogTemp,Warning,TEXT("JX_FIRE incomplete assets, using standard glove"));
}

void AJXWallConcert::PrepareWaterGloves()
{
    if(GetNetMode()==NM_DedicatedServer || !FApp::CanEverRender()) return;
    const auto GuardClass=LoadClass<AJXWaterShield>(nullptr,
        TEXT("/Game/VFX/NatureTheory/WaterVeil/Gameplay/BP_JXWaterShield.BP_JXWaterShield_C"));
    const auto GloveClass=LoadClass<AJXTidalEffect>(nullptr,
        TEXT("/Game/VFX/NatureTheory/TidalAnchor/T4_1/Gameplay/BP_JXWaterGlove.BP_JXWaterGlove_C"));
    WaterBoltClass=LoadClass<AJXWaterBolt>(nullptr,
        TEXT("/Game/VFX/NatureTheory/WaterBolt/T5_1/Gameplay/BP_JXWaterBolt.BP_JXWaterBolt_C"));
    if(!WaterBoltClass || !WaterBoltClass.GetDefaultObject()->HasArt())
    {
        WaterBoltClass=nullptr;
        UE_LOG(LogTemp,Warning,TEXT("JX_WATER missing T5.1 flight art"));
    }
    if(!GloveClass || !GloveClass->GetDefaultObject<AJXTidalEffect>()->HasGloveArt())
    {
        UE_LOG(LogTemp,Warning,TEXT("JX_WATER missing T4.1 glove art"));
        return;
    }
#if WITH_EDITOR
    // Finish just the water shaders while setting up the round. The very first
    // shot can finish before a newly edited shader is ready on a cold DDC.
    const auto* HandArt=GloveClass->GetDefaultObject<AJXTidalEffect>();
    HandArt->CurrentMaterial->EnsureIsComplete();
    HandArt->SprayMaterial->EnsureIsComplete();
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
            if(Shield->PrepareShield(GuardRadiusCm,GuardCentreBelowEyeCm))
            {
                WaterShield=Shield;
                PlayerEffectActors.Add(Shield);
            }
            else Shield->Destroy();
        }
    }
    if(!WaterShield.IsValid()) UE_LOG(LogTemp,Warning,TEXT("JX_WATER missing shield art"));
    for(int32 Side=0;Side<2;++Side)
    {
        AJXTidalEffect* Water=GetWorld()->SpawnActor<AJXTidalEffect>(GloveClass,GetActorTransform(),Params);
        if(!Water) continue;
        if(!Water->ConfigureForGlove(Side,WaterGloveGatherSeconds))
        {
            Water->Destroy();
            continue;
        }
        WaterGloves[Side]=Water;
        PlayerEffectActors.Add(Water);
    }
    if(WaterBoltClass)
    {
        if(AJXWaterBolt* First=GetWorld()->SpawnActor<AJXWaterBolt>(WaterBoltClass,GetActorTransform(),Params))
        {
            if(First->PrepareDrawing()) WaterCasts.Add(First);
            else First->Destroy();
        }
    }
    UE_LOG(LogTemp,Display,TEXT("JX_WATER gloves song=%d left=%d right=%d scale=%.3f hide=%.3f gather=%.3f"),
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
    return GloveTracking && GloveTracking->HasHand(Side) ? GloveTracking->FistCenter[Side] : Fallback;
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
    if(GetWorld()->WorldType==EWorldType::PIE && State==EState::Songs && !IsTitleShowing())
    {
        const int32 Style=FMath::Clamp(CJXReviewGlove.GetValueOnGameThread(),-1,3);
        if(ReviewStyle!=Style)
        {
            ReviewStyle=Style;
            RefreshWristGloves();
        }
        bReview=Style!=INDEX_NONE;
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
    const bool bTrackArms=bTrackedView && bPresent;
    if(GloveTracking)
    {
        if(bTrackArms) GloveTracking->Update(this,Eye,Look,DeltaSeconds);
        else GloveTracking->Reset();
        // Forward only pose edges. Leave the existing guard windows and consumption rules in charge.
        const bool bPose=bPlaying && GloveTracking->bRaised;
        if(bPose && !bGuardPoseRaised)
        {
            SetGuardPose(true);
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
            bOwnsTrackedGuard=false;
        }
    }
#if PLATFORM_ANDROID
    if(GloveTracking)
    {
        for(int32 Side=0;Side<2;++Side)
        {
            auto& Reach=GloveTracking->LiveReach[Side];
            if(!bInRound || State==EState::Practice || !GloveTracking->IsFresh(Side) ||
                bGuardPoseRaised || WristCapturesInput() || bResultsPointer)
            {
                Reach={};
                continue;
            }
            const double Extension=((GloveTracking->Wrist[Side]-Eye)|Look.Vector())/GloveTracking->UnitsPerCm;
            if(Reach.Strike(Extension,DeltaSeconds))FireFromHandInDirection(Look.Vector(),Side==0);
        }
    }
#endif
    if(!ThunderGlove && CityCosmeticForStage()==ECityCosmetic::Thunder)
    {
        ThunderGlove=MakeShared<FJXThunderGlove>();
        ThunderGlove->Initialize(*this);
    }
    const bool bThunder=bInRound && UsingThunder();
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
    for(int32 Side=0;Side<2;++Side)
    {
        const float Age=PlayerPunchAge[Side];
        if(bInRound) PlayerPunchAge[Side]=FMath::Min(Age+DeltaSeconds,PunchRecoverySeconds);
        AJXTidalEffect* Water=WaterGloves[Side].Get();
        const bool bTrackedHand=bTrackedView && GloveTracking && GloveTracking->HasHand(Side);
        const bool bShowHands=bPresent && !bTrackedView && WITH_EDITOR;
        if(auto* Light=PalmLight[Side].Get())
        {
            const bool Show=bPresent && bInRound && (bTrackedHand || bReview);
            if(Show && PalmStyle[Side]!=int32(CityCosmeticForStage()))
            {
                PalmStyle[Side]=int32(CityCosmeticForStage());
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
                    Points,Create?&Faces:nullptr);
                if(bCut)
                {
                    Window->SetWorldTransform(FTransform(GloveTracking->Wrist[Side]));
                    if(Create) Window->CreateMeshSection(0,Points,Faces,{},{},{},{},false);
                    else Window->UpdateMeshSection(0,Points,{},{},{},{});
                    if(!Window->IsVisible()) UE_LOG(LogTemp,Verbose,TEXT("JX_HAND passthrough side=%d"),Side);
                }
            }
            Window->SetVisibility(bCut);
        }
        if(Water)
        {
            // FireShotAt resets only the accepted hand, including instant small-enemy hits.
            if(Age==0.f && bInRound) Water->RewindCharge();
            Water->SetActorHiddenInGame(!bInRound || (!bShowHands && !bTrackedHand) || Age<WaterGloveHideSeconds);
        }
        const auto UpdateWater=[&](const FVector& Palm,const FVector& Axis,const FVector& Across,double UnitsPerCm)
        {
            if(!Water) return;
            // +Z is the axis of the flow, including on the mirrored left glove.
            const FQuat Rotation=FRotationMatrix::MakeFromZY(Axis,Across).ToQuat();
            Water->SetActorTransform(FTransform(Rotation,Palm,FVector(WaterGloveScale*UnitsPerCm)));
            if(!Water->IsHidden()) Water->AdvanceCharge(DeltaSeconds);
        };
        if(Water && bTrackedHand && bInRound)
        {
            const FVector Axis=GloveTracking->Axis[Side];
            const FVector Across=Water->TimeHeld>0.f ? Water->GetActorRightVector() : Look.Quaternion().GetRightVector();
            UpdateWater(GloveTracking->FistCenter[Side],Axis,Across,GloveTracking->UnitsPerCm);
        }
        if(bThunder && bTrackedHand)
            ThunderGlove->SetHand(Side,GloveTracking->Wrist[Side],GloveTracking->Axis[Side],
                GloveTracking->FistCenter[Side],GloveTracking->UnitsPerCm);
        USkeletalMeshComponent* Hand=PlayerHands[Side];
        if(!Hand) continue;
        const bool bVisible=bPresent && (bTrackedHand || bShowHands) && (!bChartTouch || Side==1);
        // Hidden skin must not suppress the independent glints, smoke, flames or wrist UI.
        Hand->SetVisibility(bShowHands && bVisible,false);
        const bool bAir=bVisible && bInRound && !bThunder && !Water && !FireGlove;
        if(PlayerGlints[Side]) PlayerGlints[Side]->SetVisibility(bAir);
        if(auto* Air=TrackedAir[Side].Get())
        {
            if(bAir && bTrackedHand)
                Air->SetWorldTransform(FTransform(GloveTracking->Axis[Side].Rotation(),
                    GloveTracking->FistCenter[Side],FVector(.135,.102,.10)*GloveTracking->UnitsPerCm));
            Air->SetVisibility(bAir && bTrackedHand);
        }
        UMaterialInterface* Overlay=bAir && bShowHands?PlayerAirWrap.Get():nullptr;
        if(Hand->GetOverlayMaterial()!=Overlay) Hand->SetOverlayMaterial(Overlay);
        if(!bVisible)
        {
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
        Idle+=FVector(-2.3,Sign*1.1,2.6)*Other;
        if(Anim && !bTrackedView)
        {
            // Keep the lower row of buttons clear and the watch inside a wide PIE view.
            const double Height=State==EState::Custom?-8.:
                (State==EState::Songs && !Side?3.5:0.);
            Anim->ReadingHeight=FMath::Lerp(Anim->ReadingHeight,Height,1.-FMath::Exp(-Dt*11.));
            Idle.Z+=Anim->ReadingHeight;
        }
        const FVector Extended(46.5,Sign*8.6,-5.6);
        const FVector Raised(FMath::Clamp((Side?41.:39.)/GuardScale,26.,37.),Sign*12.1,Side?-5.2:-4.4);
        FVector Strike=FMath::Lerp(Idle,Extended,Punch);
        Strike+=FVector(0.,Sign*FMath::Lerp(.45,1.75,Recovery),FMath::Lerp(.95,-1.9,Recovery))*Arc;
        FVector Wrist=Eye+Pose.RotateVector(FMath::Lerp(Strike,Raised,Brace));
        double Pinch=0.;
        const double Tighten=FMath::SmoothStep(0.,.054,double(Age))*(1.-FMath::SmoothStep(.21,.38,double(Age)));
        double Grip=FMath::Lerp(.16,.948,Combat)+.018*Breath;
        Grip=FMath::Lerp(Grip,1.,FMath::Max(Brace,Tighten));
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
        if(!bTrackedHand && bThunder)
            Elbow=Wrist+FMath::Lerp(Elbow-Wrist,-FVector::UpVector*Length,Brace).GetSafeNormal()*Length;
        const FVector Axis=(Wrist-Elbow).GetSafeNormal(UE_SMALL_NUMBER,Pose.GetForwardVector());
        PlayerForearmAxis[Side]=Axis;
        const FVector Relax=Pose.RotateVector(FVector(.79,-Sign*.32,.5+Combat*.12));
        const FVector DriveAxis=FMath::Lerp(Axis,Pose.RotateVector(FVector(.91,-Sign*.23,.44)),.48).GetSafeNormal();
        const FVector Block=Pose.RotateVector(FVector(.26,-Sign*.23,.94));
        const FVector Fingers=FMath::Lerp(Relax,DriveAxis,Punch);
        const FVector Back=FMath::Lerp(FVector(-.46,Sign*(.38-.39*Combat),.91),FVector(-.28,-Sign*.22,1.),Punch);
        FQuat Rotation=FRotationMatrix::MakeFromYZ(Fingers,Pose.RotateVector(Back)).ToQuat();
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
                const double Step=FMath::DegreesToRadians(570.)*Dt;
                if(Angle>Step) Rotation=Pose*FQuat::Slerp(Last,Local,Step/Angle);
            }
            DesktopHandTurn[Side]=Pose.Inverse()*Rotation;
            // Correct excess flexion without adding twist about the forearm.
            const FQuat Align=FQuat::FindBetweenNormals(Rotation.GetRightVector(),Axis);
            const double BendAngle=Align.GetAngle();
            const double Limit=FMath::DegreesToRadians(FMath::Lerp(FMath::Lerp(16.-8.*Punch,30.,ReachMenu),55.,ReachWeight));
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
        if(FireGlove) FireGlove->PresentHand(Side,Eye,Age,float(Brace),bInRound);
        if(!bTrackedHand && bInRound && (bThunder || Water))
        {
            const FVector Center=Transform.TransformPosition(FVector(0.,6.615,-1.5));
            if(bThunder) ThunderGlove->SetHand(Side,Wrist,Axis,Center);
            if(Water) UpdateWater(Center,Axis,Pose.GetRightVector(),1.);
        }
    }
    if(bThunder) ThunderGlove->BeginFrame(Eye,Look,bShowGuard,Eye-FVector::UpVector*GuardCentreBelowEyeCm,GuardRadiusCm);
}

// Swap the wearable appearance without clearing gameplay shots, changing the
// audio clock, or resetting punch, tracking or guard state.
void AJXWallConcert::RefreshWristGloves()
{
    if(State!=EState::Playing && State!=EState::Paused && !(WITH_EDITOR && State==EState::Songs))return;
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
    WaterBoltClass=nullptr;
    if(CityCosmeticForStage()==ECityCosmetic::Wind)PrepareWaterGloves();
    if(CityCosmeticForStage()==ECityCosmetic::Fire)PrepareFireGloves();
}

void AJXWallConcert::ResetPlayerPresentation()
{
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
    const auto* Glove=WaterGloves[Hand].Get();
    const FVector Palm=GloveOrigin(Hand,Glove && !Glove->IsHidden()?Glove->GetActorLocation():From);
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
        FireGlove->Impact(Point,bFirstOfPair?.19f:.32f,Hand);
        return;
    }
    if(WaterBoltClass)
    {
        // Hand and eye enemies resolve on the input frame, without a travelling shot.
        FVector Eye,Look;
        const FVector Reach=ViewGuard(Eye,Look);
        const FVector From=GloveOrigin(Hand,WaterGloves[Hand].IsValid()?WaterGloves[Hand]->GetActorLocation():Reach);
        if(AJXWaterBolt* Tide=LaunchWaterCast(From,Direction,Hand))
        {
            Tide->AdvanceDrivenFlight(Point,0.f);
            // Scale the entire effect after clamping so nearby enemies also shrink.
            constexpr double SmallEnemyScale=.80;
            const double Radius=SmallEnemyScale*FMath::Clamp(FVector::Distance(Eye,Point)*.085,25.,425.);
            Tide->SplashAt(Point,-Direction,float(Radius),true);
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
    if(AJXWaterShield* Shield=WaterShield.Get())return Shield->Absorb(Point);
    if(UsingThunder())
    {
        ThunderGlove->Absorb(Point);
        return true;
    }
    if(!PlayerShieldFX || !PlayerShieldFX->HasPresentation()) return false;
    PlayerShieldFX->Absorb(Point);
    return true;
}
