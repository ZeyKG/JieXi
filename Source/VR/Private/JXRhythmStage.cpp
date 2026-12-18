#include "JXRhythmStage.h"

#include "AudioDevice.h"
#include "BWBallEmitter.h"
#include "Camera/CameraComponent.h"
#include "Components/AudioComponent.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/InputComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "JXPortal.h"
#include "JXPortalPreview.h"
#include "JXPrototypeGameMode.h"
#include "JXHealthBarComponent.h"
#include "JXRhythmAudio.h"
#include "JXRhythmLayout.h"
#include "JXRhythmPortalViews.h"
#include "JXSeamlessWorld.h"
#include "JXXRCharacter.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Quartz/AudioMixerClockHandle.h"
#include "Quartz/QuartzSubsystem.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"
#include "UObject/ConstructorHelpers.h"
#include "UObject/Package.h"

DEFINE_LOG_CATEGORY_STATIC(LogJXRhythm, Log, All);

namespace
{
    constexpr int32 LeftGate = 0;
    constexpr int32 CityGate = 1;
    constexpr int32 RightGate = 2;
    constexpr int32 GateCount = 3;
    constexpr float DefaultDwellSeconds = .36f;
    constexpr float PreviewSeconds = 3.2f;
    constexpr double AimConeCosine = .97437; // 13 degrees
    constexpr float PalmReach = 16.f;
    constexpr float PalmSpeed = 110.f;
    constexpr float CalibrationSeconds = .9f;
    constexpr float RecoverySeconds = .75f;
    constexpr double DesktopWalkRadius = 240.0;
    constexpr double DesktopBrakeMargin = 22.0;
    const TCHAR* GateTemplates[] = {TEXT("L_JX_OutdoorGrove"), TEXT("L_JX_OutdoorCity"), TEXT("L_JX_OutdoorAstral")};

    bool IsReturning(EJXRhythmPhase Phase)
    {
        return Phase == EJXRhythmPhase::FirstReturn || Phase == EJXRhythmPhase::SecondReturn;
    }

    const TCHAR* const GateNames[] = {TEXT("LEFT"), TEXT("CENTER"), TEXT("RIGHT")};
    const TCHAR* const TrackNames[] = {TEXT("COPPER CURRENT"), TEXT("FOUNDRY RELAY"), TEXT("ORBITAL ECHO")};

    bool IsTerminal(EJXRhythmPhase Phase)
    {
        return Phase == EJXRhythmPhase::Won || Phase == EJXRhythmPhase::Missed;
    }
}

AJXRhythmStage::AJXRhythmStage()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PostUpdateWork;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("StageRoot")));
    PortalViews = CreateDefaultSubobject<UJXRhythmPortalViews>(TEXT("BossViews"));
    PortalViews->AddTickPrerequisiteActor(this);
    Instructions = CreateDefaultSubobject<UTextRenderComponent>(TEXT("Instructions"));
    Instructions->SetupAttachment(GetRootComponent());
    Instructions->SetHorizontalAlignment(EHTA_Center);
    Instructions->SetWorldSize(8.f);
    Instructions->SetTextRenderColor(FColor(225, 242, 255));
    Instructions->SetVisibility(false);
    Status = CreateDefaultSubobject<UTextRenderComponent>(TEXT("StageStatus"));
    Status->SetupAttachment(GetRootComponent());
    Status->SetHorizontalAlignment(EHTA_Center);
    Status->SetWorldSize(6.f);
    Status->SetTextRenderColor(FColor(224, 234, 248));
    Status->SetVisibility(false);

    static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Aperture(
        TEXT("/Game/BetweenWorlds/PortalPreviews/M_JX_XRPortalAperture"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> BallGlow(
        TEXT("/Game/BetweenWorlds/Materials/M_JX_AstralAccent"));
    ApertureMaterial = Aperture.Object;
    Ball = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("RhythmBall"));
    Ball->SetupAttachment(GetRootComponent());
    Ball->SetStaticMesh(Sphere.Object);
    Ball->SetMaterial(0, BallGlow.Object);
    Ball->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Ball->SetCastShadow(false);
    Ball->SetRelativeScale3D(FVector(.145));
    Ball->SetVisibility(false);
    for (int32 Index = 0; Index < 4; ++Index)
    {
        const FName Name(*FString::Printf(TEXT("ReturnTrail%d"), Index));
        UStaticMeshComponent* Trace = CreateDefaultSubobject<UStaticMeshComponent>(Name);
        Trace->SetupAttachment(GetRootComponent());
        Trace->SetStaticMesh(Sphere.Object);
        Trace->SetMaterial(0, BallGlow.Object);
        Trace->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Trace->SetCastShadow(false);
        Trace->SetRelativeScale3D(FVector(.095 - .016 * Index));
        Trace->SetVisibility(false);
        Trail.Add(Trace);

        const FName GuideName(*FString::Printf(TEXT("StrikeGuide%d"), Index));
        UStaticMeshComponent* Guide = CreateDefaultSubobject<UStaticMeshComponent>(GuideName);
        Guide->SetupAttachment(GetRootComponent());
        Guide->SetStaticMesh(Sphere.Object);
        Guide->SetMaterial(0, BallGlow.Object);
        Guide->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Guide->SetCastShadow(false);
        Guide->SetRelativeScale3D(FVector(.027));
        Guide->SetVisibility(false);
        StrikeGuides.Add(Guide);
    }

    PreviewAudio = CreateDefaultSubobject<UAudioComponent>(TEXT("ExclusivePreview"));
    MusicAudio = CreateDefaultSubobject<UAudioComponent>(TEXT("MainTrack"));
    AccentAudio = CreateDefaultSubobject<UAudioComponent>(TEXT("SharedImpact"));
    for (UAudioComponent* Audio : {PreviewAudio.Get(), MusicAudio.Get(), AccentAudio.Get()})
    {
        Audio->SetupAttachment(GetRootComponent());
        Audio->bAutoActivate = false;
        Audio->bAllowSpatialization = false;
        Audio->bIsUISound = false;
    }
    PreviewAudio->SetVolumeMultiplier(.55f);
    MusicAudio->SetVolumeMultiplier(.7f);
    AccentAudio->SetVolumeMultiplier(.9f);

    GateCueAudio = CreateDefaultSubobject<UAudioComponent>(TEXT("DirectionalGateCue"));
    GateCueAudio->SetupAttachment(GetRootComponent());
    GateCueAudio->bAutoActivate = false;
    GateCueAudio->bAllowSpatialization = true;
    GateCueAudio->bOverrideAttenuation = true;
    FSoundAttenuationSettings GateAttenuation;
    GateAttenuation.bSpatialize = true;
    GateAttenuation.AttenuationShapeExtents = FVector(130., 0., 0.);
    GateAttenuation.FalloffDistance = 580.f;
    GateCueAudio->SetAttenuationOverrides(GateAttenuation);
}

bool AJXRhythmStage::IsRhythmWorld(const UWorld* World)
{
    if (!World) return false;
    const FString Map = FPackageName::GetShortName(UWorld::RemovePIEPrefix(World->GetOutermost()->GetName()));
    return Map == TEXT("L_JX_MusicStage") ||
        (Map == TEXT("L_JX_SeamlessLab") && !FParse::Param(FCommandLine::Get(), TEXT("JXLegacyCombat")));
}

AJXRhythmStage* AJXRhythmStage::Find(const UWorld* World)
{
    const AJXPrototypeGameMode* Mode = World ? Cast<AJXPrototypeGameMode>(World->GetAuthGameMode()) : nullptr;
    return Mode ? Mode->GetRhythmStage() : nullptr;
}

AJXRhythmStage::FWorldEntry AJXRhythmStage::GetEntry(int32 Index) const
{
    const FName Guardian(TEXT("BP_JX_RealityEmitter_C_0"));
    static const TCHAR* Names[] = {TEXT("PULSE GROVE"), TEXT("INVERTED CITY"), TEXT("ASTRAL GALLERY")};
    static const FLinearColor Colors[] = {FLinearColor(1.f, .56f, .11f), FLinearColor(1.f, .17f, .12f),
        FLinearColor(.24f, .63f, 1.f)};
    const FString Path = FString::Printf(TEXT("/Game/BetweenWorlds/Maps/%s.%s"), GateTemplates[Index], GateTemplates[Index]);
    FWorldEntry Entry;
    Entry.Destination = TSoftObjectPtr<UWorld>(FSoftObjectPath(Path));
    Entry.DisplayName = FText::FromString(Names[Index]);
    Entry.BossName = Guardian;
    Entry.Color = Colors[Index];
    if (Index == LeftGate)
    {
        Entry.Track = GroveTrack;
        Entry.AuthoredBPM = GroveBPM;
        Entry.AuthoredFirstBeatSeconds = GroveFirstBeatSeconds;
        Entry.CreateTemporaryTrack = &JXRhythmAudio::CreateTemporaryGroveTrack;
        Entry.TemporaryBPM = JXRhythmAudio::GroveBeatsPerMinute;
    }
    else if (Index == RightGate)
    {
        Entry.Track = AstralTrack;
        Entry.AuthoredBPM = AstralBPM;
        Entry.AuthoredFirstBeatSeconds = AstralFirstBeatSeconds;
        Entry.CreateTemporaryTrack = &JXRhythmAudio::CreateTemporaryAstralTrack;
        Entry.TemporaryBPM = JXRhythmAudio::AstralBeatsPerMinute;
    }
    else
    {
        Entry.Track = CityTrack;
        Entry.AuthoredBPM = CityBPM;
        Entry.AuthoredFirstBeatSeconds = CityFirstBeatSeconds;
        Entry.CreateTemporaryTrack = &JXRhythmAudio::CreateTemporaryCityTrack;
        Entry.TemporaryBPM = JXRhythmAudio::BeatsPerMinute;
    }
    if (const FJXRhythmWorldSlot* Slot = Layout ? Layout->GetWorldSlot(Index) : nullptr)
    {
        if (!Slot->Destination.IsNull()) Entry.Destination = Slot->Destination;
        if (!Slot->DisplayName.IsEmpty()) Entry.DisplayName = Slot->DisplayName;
        Entry.BossName = Slot->BossActorName;
        Entry.Color = Slot->PortalColor;
        if (!Slot->Track.IsNull())
        {
            Entry.Track = Slot->Track;
            Entry.AuthoredFirstBeatSeconds = Slot->FirstBeatSeconds;
        }
        if (Slot->BPM > 0.f) Entry.AuthoredBPM = Slot->BPM;
        Entry.StrikeEarlySeconds = Slot->StrikeEarlySeconds;
        Entry.StrikeLateSeconds = Slot->StrikeLateSeconds;
    }
    return Entry;
}

bool AJXRhythmStage::InitializeStage(const FVector& Eye, const FVector& Forward)
{
    if (bEntryInvalid) return false;
    if (!Streaming)
    {
        if (TActorIterator<AJXSeamlessWorld> It(GetWorld()); It) Streaming = *It;
    }
    ULevel* Hub = Streaming && Streaming->IsReady() ? Streaming->GetActiveVisibleLevel() : nullptr;
    if (!Hub || !ApertureMaterial) return false;
    if (TActorIterator<AJXRhythmLayout> It(GetWorld()); It) Layout = *It;
    if (!Layout && FPackageName::GetShortName(UWorld::RemovePIEPrefix(GetWorld()->GetOutermost()->GetName())) ==
        TEXT("L_JX_MusicStage"))
    {
        bEntryInvalid = true;
        UE_LOG(LogJXRhythm, Error, TEXT("JX music entry needs the saved Rhythm Layout actor"));
        return false;
    }

    StageForward = Forward.GetSafeNormal2D();
    if (StageForward.IsNearlyZero()) return false;
    StageEye = Eye;
    ViewerEye = Eye;
    ViewerForward = StageForward;
    StageFloor = FVector(Eye.X, Eye.Y, Eye.Z - 165.0);
    Gates.SetNum(GateCount);
    GateMaterials.SetNum(GateCount);
    for (AActor* Actor : Hub->Actors)
    {
        if (ABWBallEmitter* Emitter = Cast<ABWBallEmitter>(Actor))
            Emitter->SetEmitterEnabled(false);
        if (AJXPortal* Gate = Cast<AJXPortal>(Actor))
        {
            for (int32 Index = 0; Index < Gates.Num(); ++Index)
                if (Gate->DestinationMap.GetAssetName() == GateTemplates[Index]) Gates[Index] = Gate;
        }
    }
    for (AJXPortal* Gate : Gates)
        if (!IsValid(Gate))
        {
            bEntryInvalid = true;
            UE_LOG(LogJXRhythm, Error, TEXT("JX music entry needs all three Reality portal actors"));
            return false;
        }

    TemporaryTracks.SetNum(GateCount);
    for (int32 Index = 0; Index < GateCount; ++Index) GetTrack(Index);
    for (int32 Index = 0; Index < Gates.Num(); ++Index)
    {
        AJXPortal* Gate = Gates[Index];
        Gate->SetActorTickEnabled(false);
        Gate->SetActorEnableCollision(false);
        Gate->PortalPreview->SetComponentTickEnabled(false);
        if (Gate->Label)
        {
            SetSongGateLabel(Index);
            Gate->Label->SetVisibility(true);
        }
        GateMaterials[Index] = UMaterialInstanceDynamic::Create(ApertureMaterial, this);
        SetGateAperture(Index, Index, false);
    }
    ApplyDoorLayout(false);

    if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
    {
        if (AJXDesktopCharacter* Pawn = Cast<AJXDesktopCharacter>(PC->GetPawn()))
        {
            StageFloor.Z = Pawn->GetActorLocation().Z - Pawn->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
            FHitResult FloorHit;
            const FCollisionQueryParams Query(SCENE_QUERY_STAT(RhythmFloor), false, Pawn);
            if (GetWorld()->LineTraceSingleByChannel(FloorHit, StageFloor + FVector(0., 0., 20.),
                StageFloor - FVector(0., 0., 25.), ECC_Pawn, Query) && FloorHit.ImpactNormal.Z >= .9)
                StageFloor.Z = FloorHit.ImpactPoint.Z;
            Pawn->GetCharacterMovement()->DisableMovement();
            Pawn->ShieldDisplay->SetVisibility(false);
            Pawn->HandMarker->SetVisibility(false);
        }
    }
    bSyntheticGaze = FParse::Param(FCommandLine::Get(), TEXT("JXRhythmStageSmoke"));
    Instructions->SetWorldLocation(StageEye + StageForward * 235.f - FVector(0., 0., 96.));
    Instructions->SetWorldRotation((-StageForward).Rotation());
    const APlayerController* Controller = GetWorld()->GetFirstPlayerController();
    const bool bUseWorldPrompts = Controller && IsValid(Cast<AJXXRCharacter>(Controller->GetPawn()));
    Instructions->SetVisibility(bUseWorldPrompts);
    Status->SetWorldLocation(Instructions->GetComponentLocation() + FVector(0., 0., 19.));
    Status->SetWorldRotation(Instructions->GetComponentRotation());
    Status->SetVisibility(bUseWorldPrompts);
    AccentAudio->SetSound(JXRhythmAudio::CreateSharedAccent(this));
    GateCueAudio->SetSound(JXRhythmAudio::CreateGateCue(this));
    bReady = true;
    const FVector CityLocal = FTransform(StageForward.Rotation(), StageEye).InverseTransformPosition(GetGateCenter(CityGate));
    UE_LOG(LogJXRhythm, Display, TEXT("JXRhythm selection ready: authored-layout=%d actor=%s city-local=%s forward-reach=%.1f"),
        IsValid(Layout), *GetNameSafe(Layout), *CityLocal.ToCompactString(), Layout ? Layout->ForwardReachCm : 51.f);
    return true;
}

void AJXRhythmStage::CaptureBattleFrame()
{
    FVector Eye = ViewerEye;
    FVector Forward = ViewerForward;
    double FloorZ = StageFloor.Z;
    const APlayerController* PC = GetWorld()->GetFirstPlayerController();
    const AJXDesktopCharacter* Player = PC ? Cast<AJXDesktopCharacter>(PC->GetPawn()) : nullptr;
    if (Player && !Player->UsesTrackedXR())
    {
        Eye = Player->Camera->GetComponentLocation();
        Forward = PC->GetControlRotation().Vector().GetSafeNormal2D();
        FloorZ = Player->GetActorLocation().Z - Player->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        const FVector Feet(Eye.X, Eye.Y, FloorZ);
        FHitResult FloorHit;
        const FCollisionQueryParams Query(SCENE_QUERY_STAT(RhythmSongFloor), false, Player);
        if (GetWorld()->LineTraceSingleByChannel(FloorHit, Feet + FVector(0., 0., 20.),
            Feet - FVector(0., 0., 25.), ECC_Pawn, Query) && FloorHit.ImpactNormal.Z >= .9)
            FloorZ = FloorHit.ImpactPoint.Z;
    }

    if (Forward.IsNearlyZero()) Forward = ViewerForward.IsNearlyZero() ? StageForward : ViewerForward;
    BattleEye = ViewerEye = Eye;
    ViewerForward = Forward;
    BattleFrame = FTransform(Forward.Rotation(), FVector(Eye.X, Eye.Y, FloorZ));
    UE_LOG(LogJXRhythm, Display, TEXT("JXRhythm song frame floor=%s yaw=%.2f eye=%s"),
        *BattleFrame.GetLocation().ToCompactString(), BattleFrame.Rotator().Yaw, *BattleEye.ToCompactString());
}

void AJXRhythmStage::ApplyDoorLayout(bool bBattle)
{
    const FVector Anchor = bBattle ? BattleFrame.GetLocation() + FVector(0., 0., AJXRhythmLayout::BattleDoorReferenceHeightCm) : StageEye;
    const FTransform StageFrame(bBattle ? BattleFrame.GetRotation() : StageForward.Rotation().Quaternion(), Anchor);
    for (int32 Index = 0; Index < Gates.Num(); ++Index)
    {
        FTransform Local;
        if (Layout)
        {
            Local = bBattle ? Layout->GetBattleDoorTransform(Index)
                            : Layout->GetSelectionDoorTransform(Index);
        }
        else if (bBattle)
        {
            Local = AJXRhythmLayout::GetDefaultDoorTransform(Index, true);
        }
        else
        {
            const FVector Direction = FVector::ForwardVector.RotateAngleAxis(29.f * (Index - CityGate), FVector::UpVector);
            Local = FTransform((-Direction).Rotation(), Direction * 280.f - FVector(0., 0., 38.), FVector(.72));
        }
        AJXPortal* Gate = Gates[Index];
        Gate->SetActorTransform(Local * StageFrame, false, nullptr, ETeleportType::TeleportPhysics);
        Gate->Label->SetWorldRotation(Gate->GetActorRotation());
        if (!bBattle || !Gate->DoorVisual->GetStaticMesh()) continue;

        const UStaticMeshComponent& Visual = *Gate->DoorVisual;
        const FTransform& VisualTransform = Visual.GetComponentTransform();
        const FBox Bounds = Visual.GetStaticMesh()->GetBoundingBox();
        const FVector Extent = Bounds.GetExtent();
        const FVector HalfX = VisualTransform.TransformVector(FVector(Extent.X, 0., 0.));
        const FVector HalfY = VisualTransform.TransformVector(FVector(0., Extent.Y, 0.));
        const FVector HalfZ = VisualTransform.TransformVector(FVector(0., 0., Extent.Z));
        const auto ProjectHalfSize = [&HalfX, &HalfY, &HalfZ](const FVector& Axis)
        {
            return FMath::Abs(FVector::DotProduct(HalfX, Axis)) + FMath::Abs(FVector::DotProduct(HalfY, Axis))
                + FMath::Abs(FVector::DotProduct(HalfZ, Axis));
        };
        const FVector Center = VisualTransform.TransformPosition(Bounds.GetCenter());
        FJXRhythmGateOpening& Opening = GateOpenings[Index];
        Opening.Plane = FTransform(Gate->GetActorQuat(), Center);
        Opening.HalfSizeCm = FVector2D(ProjectHalfSize(Gate->GetActorRightVector()), ProjectHalfSize(Gate->GetActorUpVector()));
        UE_LOG(LogJXRhythm, Display, TEXT("JXRhythm battle gate=%s center=%s opening=%.1fx%.1fcm bottom=%.1fcm"),
            GateNames[Index], *Center.ToCompactString(), 2. * Opening.HalfSizeCm.X, 2. * Opening.HalfSizeCm.Y,
            Center.Z - Opening.HalfSizeCm.Y);
    }
}

bool AJXRhythmStage::CanDesktopWalk() const
{
    return bReady && SelectedIndex != INDEX_NONE && !bWaitingForBoss && PortalViews->IsReady()
        && !bManuallyPaused && !bTrackingPaused;
}

FVector AJXRhythmStage::ConstrainDesktopWalkInput(const FVector& PawnLocation, const FVector& WorldInput) const
{
    if (!CanDesktopWalk() || WorldInput.IsNearlyZero()) return FVector::ZeroVector;

    FVector Input = WorldInput;
    const FVector Offset = PawnLocation - BattleFrame.GetLocation();
    if (Offset.SizeSquared2D() > FMath::Square(DesktopWalkRadius - DesktopBrakeMargin))
    {
        const FVector Outward = Offset.GetSafeNormal2D();
        Input -= Outward * FMath::Max(0., FVector::DotProduct(Input, Outward));
    }
    if (Input.IsNearlyZero()) return FVector::ZeroVector;

    const FVector Sample = FVector(PawnLocation.X, PawnLocation.Y, BattleFrame.GetLocation().Z) + Input.GetSafeNormal2D() * 25.;
    FHitResult FloorHit;
    const APlayerController* PC = GetWorld()->GetFirstPlayerController();
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(RhythmWalkFloor), false, PC ? PC->GetPawn() : nullptr);
    return GetWorld()->LineTraceSingleByChannel(FloorHit, Sample + FVector(0., 0., 9.),
        Sample - FVector(0., 0., 12.), ECC_Pawn, Query) && FloorHit.ImpactNormal.Z >= .9
        ? Input : FVector::ZeroVector;
}

void AJXRhythmStage::ResetCrossingSamples()
{
    for (FJXRhythmGateCrossing& Sample : CrossingSamples) Sample.Reset();
}

void AJXRhythmStage::SampleDesktopTraversal(const FVector& Eye, const FVector& Forward)
{
    SampleTraversal(Eye, Forward, nullptr);
}

void AJXRhythmStage::SampleTraversal(const FVector& Eye, const FVector& Forward, const AJXXRCharacter* XRPlayer)
{
    if (Eye.ContainsNaN() || Forward.ContainsNaN())
    {
        ResetCrossingSamples();
        return;
    }
    ViewerEye = Eye;
    const FVector Flat = Forward.GetSafeNormal2D();
    if (!Flat.IsNearlyZero()) ViewerForward = Flat;
    PortalViews->SetViewerPose(Eye, Forward);
    if (!CanDesktopWalk())
    {
        ResetCrossingSamples();
        bTraversalHasValidBounds = false;
        return;
    }

    bTraversalHasValidBounds = false;
    for (int32 Index = 0; Index < Gates.Num(); ++Index)
    {
        AJXPortal& Door = *Gates[Index];
        const FVector Center = Door.GetActorLocation();
        if (XRPlayer && !XRPlayer->CanUseRhythmGate(Eye, Center, Door.GetActorForwardVector()))
        {
            CrossingSamples[Index].Reset();
            continue;
        }
        bTraversalHasValidBounds = true;
        const FJXRhythmGateOpening& Opening = GateOpenings[Index];
        const FVector UpperBody = Eye - FVector(0., 0., 40.);
        const EJXRhythmGateCrossing Result = CrossingSamples[Index].Sample(Opening, UpperBody, bInDestination);
        if (Result == EJXRhythmGateCrossing::None) continue;

        const bool bInside = Result == EJXRhythmGateCrossing::EnterWorld;
        if (!PortalViews->SetPlayerInDestination(bInside)) continue;
        bInDestination = bInside;
        ++GateCrossingCount;
        RedirectFlightAfterCrossing();
        ResetCrossingSamples();
        // Arm the crossed gate on the far side so a deliberate walk back can reverse immediately.
        CrossingSamples[Index].Sample(Opening, UpperBody, bInDestination);
        UE_LOG(LogJXRhythm, Display, TEXT("JXRhythm layer crossing gate=%s inside=%d count=%d eye=%s music=%.3f ball=%s round=%u"),
            GateNames[Index], bInDestination, GateCrossingCount, *Eye.ToCompactString(), GetMusicTime(),
            *GetNameSafe(Ball), RoundSerial);
        break;
    }
}

void AJXRhythmStage::SetGateVisible(int32 Index, bool bVisible)
{
    AJXPortal* Gate = Gates[Index];
    Gate->SetActorHiddenInGame(!bVisible);
    TArray<AActor*> Attached;
    Gate->GetAttachedActors(Attached, true, true);
    for (AActor* Part : Attached)
    {
        Part->SetActorHiddenInGame(!bVisible);
        Part->SetActorEnableCollision(false);
    }
}

void AJXRhythmStage::SetGateAperture(int32 Index, int32 WorldIndex, bool bFill)
{
    AJXPortal* Gate = Gates[Index];
    UMaterialInstanceDynamic* Material = GateMaterials[Index];
    const FWorldEntry Entry = GetEntry(WorldIndex);
    if (bFill)
    {
        const FString Theme = FString(GateTemplates[WorldIndex]).RightChop(FCString::Strlen(TEXT("L_JX_Outdoor")));
        const FString Name = TEXT("T_JX_Portal_") + Theme;
        const FString Path = FString::Printf(TEXT("/Game/BetweenWorlds/PortalPreviews/%s.%s"), *Name, *Name);
        if (UTexture2D* Texture = LoadObject<UTexture2D>(nullptr, *Path))
            Material->SetTextureParameterValue(TEXT("PortalView"), Texture);
    }
    Material->SetScalarParameterValue(TEXT("FillAperture"), bFill ? 1.f : 0.f);
    Material->SetVectorParameterValue(TEXT("PortalRim"), Entry.Color * (bFill ? 2.2f : .9f));
    Gate->DoorVisual->SetMaterial(0, Material);
    Gate->DoorVisual->SetVisibility(true);
    Gate->Light->SetLightColor(Entry.Color);
    Gate->Light->SetIntensity(bFill ? 130.f : 25.f);
}

FVector AJXRhythmStage::GetGateCenter(int32 Index) const
{
    return Gates.IsValidIndex(Index) && IsValid(Gates[Index]) ? Gates[Index]->GetActorLocation() : FVector::ZeroVector;
}

void AJXRhythmStage::UpdateGaze(const FVector& Eye, const FVector& Forward, float DeltaSeconds)
{
    if (!bReady && !InitializeStage(Eye, Forward)) return;
    if (SelectedIndex != INDEX_NONE) return;
    int32 Candidate = INDEX_NONE;
    double Best = AimConeCosine;
    for (int32 Index = 0; Index < Gates.Num(); ++Index)
    {
        const FVector Center = GetGateCenter(Index) + FVector(0., 0., 24.);
        const double Facing = FVector::DotProduct(Forward.GetSafeNormal(), (Center - Eye).GetSafeNormal());
        if (Facing > Best)
        {
            Best = Facing;
            Candidate = Index;
        }
    }
    if (Candidate != GazeCandidate)
    {
        if (GazeCandidate != INDEX_NONE) SetGateAperture(GazeCandidate, GazeCandidate, false);
        if (PreviewIndex != INDEX_NONE) SetPreview(INDEX_NONE);
        GazeCandidate = Candidate;
        GazeTime = 0.f;
        return;
    }
    if (Candidate == INDEX_NONE || PreviewIndex == Candidate) return;
    GazeTime += FMath::Clamp(DeltaSeconds, 0.f, .10f);
    const float Dwell = Layout ? FMath::Clamp(Layout->DwellSeconds, .22f, 1.5f) : DefaultDwellSeconds;
    const FWorldEntry Entry = GetEntry(Candidate);
    GateMaterials[Candidate]->SetVectorParameterValue(TEXT("PortalRim"),
        Entry.Color * FMath::Lerp(.9f, 3.f, FMath::Clamp(GazeTime / Dwell, 0.f, 1.f)));
    if (GazeTime >= Dwell) SetPreview(Candidate);
}

void AJXRhythmStage::UpdateXRPose(const FVector& Eye, const FVector& Forward, float DeltaSeconds)
{
    bTrackingRequired = true;
    bHeadTracking = true;
    if (bReady)
    {
        const APlayerController* PC = GetWorld()->GetFirstPlayerController();
        if (const AJXXRCharacter* XRPlayer = PC ? Cast<AJXXRCharacter>(PC->GetPawn()) : nullptr)
            SampleTraversal(Eye, Forward, XRPlayer);
        UpdateGaze(Eye, Forward, DeltaSeconds);
        return;
    }
    const FVector Flat = Forward.GetSafeNormal2D();
    if (Flat.IsNearlyZero()) return;
    if (CalibrationHeld <= 0.f || FVector::DotProduct(Flat, CalibrationForward) < .986 ||
        FVector::DistSquared(CalibrationEye, Eye) > FMath::Square(12.))
    {
        CalibrationEye = Eye;
        CalibrationForward = Flat;
        CalibrationHeld = 0.f;
        Instructions->SetWorldLocation(Eye + Flat * 165.f - FVector(0., 0., 22.));
        Instructions->SetWorldRotation((-Flat).Rotation());
        Instructions->SetVisibility(true);
    }
    CalibrationHeld += FMath::Clamp(DeltaSeconds, 0.f, .1f);
    const FText Prompt = FText::FromString(CalibrationHeld >= CalibrationSeconds
        ? TEXT("SHOW ONE OPEN HAND AT CHEST HEIGHT") : TEXT("STAND OR SIT STILL\nLOOK STRAIGHT AHEAD"));
    if (!Instructions->Text.EqualTo(Prompt)) Instructions->SetText(Prompt);
}

USoundBase* AJXRhythmStage::GetTrack(int32 Index)
{
    const FWorldEntry Entry = GetEntry(Index);
    if (!Entry.Track.IsNull())
        if (USoundBase* Authored = Entry.Track.LoadSynchronous()) return Authored;
    if (!TemporaryTracks[Index]) TemporaryTracks[Index] = Entry.CreateTemporaryTrack(this);
    return TemporaryTracks[Index];
}

FString AJXRhythmStage::GetSongName(int32 Index, const FWorldEntry& Entry) const
{
    return TemporaryTracks[Index] ? FString(TrackNames[Index]) : Entry.Track.GetAssetName();
}

void AJXRhythmStage::SetSongGateLabel(int32 Index)
{
    const FWorldEntry Entry = GetEntry(Index);
    UTextRenderComponent* Label = Gates[Index]->Label;
    Label->SetWorldSize(10.f);
    Label->SetText(FText::FromString(GetSongName(Index, Entry) + TEXT("\n") + Entry.DisplayName.ToString()));
    Label->SetTextRenderColor(FMath::Lerp(FLinearColor::White, Entry.Color, .78f).ToFColor(true));
}

void AJXRhythmStage::LoadBossViews(int32 WorldIndex, bool bBattle)
{
    const FWorldEntry Entry = GetEntry(WorldIndex);
    const AJXRhythmLayout* Presentation = Layout ? Layout.Get() : GetDefault<AJXRhythmLayout>();
    const bool bLoadStarted = bBattle
        ? PortalViews->LoadAligned(Entry.Destination, Entry.BossName, Streaming->GetActiveVisibleLevel(), BattleFrame, GateCount)
        : PortalViews->Load(Entry.Destination, Entry.BossName, 1, Presentation->RemoteSideViewDegrees);
    if (!bLoadStarted) return;
    if (bBattle)
    {
        for (int32 Gate = 0; Gate < GateCount; ++Gate)
        {
            PortalViews->ApplyPortal(Gate, Gates[Gate]);
            PortalViews->SetRim(Gate, Entry.Color * 2.2f);
        }
    }
    else
    {
        PortalViews->ApplyPortal(0, Gates[WorldIndex]);
        PortalViews->SetRim(0, Entry.Color * 2.2f);
    }
}

void AJXRhythmStage::SetPreview(int32 Index)
{
    PreviewAudio->Stop();
    PreviewEnd = 0.0;
    PortalViews->Clear();
    if (PreviewIndex != INDEX_NONE) SetGateAperture(PreviewIndex, PreviewIndex, false);
    PreviewIndex = Index;
    if (Index != INDEX_NONE)
    {
        SetGateAperture(Index, Index, true);
        if (USoundBase* Track = GetTrack(Index))
        {
            PreviewAudio->SetSound(Track);
            PreviewAudio->Play();
            PreviewEnd = GetWorld()->GetTimeSeconds() + PreviewSeconds;
        }
        LoadBossViews(Index, false);
    }
    UE_LOG(LogJXRhythm, Display, TEXT("JXRhythm preview index=%d playing=%d"), Index, PreviewAudio->IsPlaying());
}

void AJXRhythmStage::Confirm()
{
    if (!bReady)
    {
        if (bCanCalibrateWithController && bHeadTracking && CalibrationHeld >= CalibrationSeconds)
            InitializeStage(CalibrationEye, CalibrationForward);
        return;
    }
    if (bTrackingPaused) return;
    if (bManuallyPaused) { TogglePause(); return; }
    if (SelectedIndex != INDEX_NONE)
    {
        if (IsTerminal(Battle.GetPhase())) StartRound();
        return;
    }
    if (PreviewIndex == INDEX_NONE || !GetTrack(PreviewIndex)) return;
    CaptureBattleFrame();
    SelectedIndex = PreviewIndex;
    SetPreview(INDEX_NONE);
    bInDestination = false;
    GateCrossingCount = 0;
    ResetCrossingSamples();
    ApplyDoorLayout(true);
    for (int32 Index = 0; Index < GateCount; ++Index)
    {
        SetGateAperture(Index, SelectedIndex, true);
        Gates[Index]->Label->SetWorldSize(13.f);
        Gates[Index]->Label->SetText(FText::FromString(GateNames[Index]));
        Gates[Index]->Label->SetTextRenderColor(FColor(235, 240, 250));
    }
    LoadBossViews(SelectedIndex, true);
    bWaitingForBoss = true;
    WaitingSince = GetWorld()->GetTimeSeconds();
    UE_LOG(LogJXRhythm, Display, TEXT("JXRhythm confirmed index=%d"), SelectedIndex);
}

void AJXRhythmStage::StopMusic()
{
    MusicAudio->Stop();
    MusicAudio->SetPaused(false);
    GateCueAudio->Stop();
    GateCueAudio->SetPaused(false);
    if (MusicClock)
        if (UQuartzSubsystem* Quartz = GetWorld()->GetSubsystem<UQuartzSubsystem>())
            Quartz->DeleteClockByName(this, ClockName);
    MusicClock = nullptr;
    MusicStart = 0.0;
    PauseStart = 0.0;
    PausedMusicTime = 0.0;
    ClockPendingSince = 0.0;
    bQuartzResuming = false;
}

void AJXRhythmStage::StartRound()
{
    StopMusic();
    AccentAudio->Stop();
    bWaitingForBoss = false;
    const FWorldEntry Entry = GetEntry(SelectedIndex);
    USoundBase* Track = GetTrack(SelectedIndex);
    if (!Track) { ReturnToSelection(); return; }
    const EJXRhythmWorld WorldStyle = SelectedIndex == LeftGate ? EJXRhythmWorld::Grove
        : SelectedIndex == RightGate ? EJXRhythmWorld::Astral : EJXRhythmWorld::City;
    FJXRhythmChart Chart = FJXRhythmChart::ForWorld(WorldStyle);
    const bool bTemporary = Track == TemporaryTracks[SelectedIndex];
    Chart.BeatsPerMinute = bTemporary ? Entry.TemporaryBPM : Entry.AuthoredBPM;
    Chart.FirstBeatSeconds = bTemporary ? 0.0 : Entry.AuthoredFirstBeatSeconds;
    RoundMusicEnd = Chart.TimeAtBeat(Chart.EndBeat);
    if (Layout)
    {
        Chart.FirstBeatSeconds += FMath::Clamp(Layout->TimingOffsetMs, -200.f, 200.f) * .001;
        Chart.InboundSpeedMultiplier = FMath::Clamp(Layout->InboundSpeedMultiplier, 1.f, 1.7f);
    }
    for (int32 Gate = 0; Gate < GateCount; ++Gate)
        Chart.GatePathCm[Gate] = GetGatePathCm(static_cast<EJXRhythmSide>(Gate));
    for (FJXRhythmPhrase& Phrase : Chart.Phrases)
    {
        if (Entry.StrikeEarlySeconds > 0.f) Phrase.StrikeEarlySeconds = Entry.StrikeEarlySeconds;
        if (Entry.StrikeLateSeconds > 0.f) Phrase.StrikeLateSeconds = Entry.StrikeLateSeconds;
    }
    if (!Battle.Start(Chart))
    {
        UE_LOG(LogJXRhythm, Error, TEXT("JXRhythm invalid chart for %s"), *Entry.Destination.GetAssetName());
        ReturnToSelection();
        return;
    }
    AccentCount = 0;
    Flight = {};
    GateCueCount = 0;
    StrikeCount = 0;
    AccurateStrikes = 0;
    LastImpact = -10.0;
    LastImpactGate = INDEX_NONE;
    bLastImpactBrokeCore = false;
    PortalViews->SetBossPose({});
    MusicAudio->SetSound(Track);
    MusicStart = GetWorld()->GetTimeSeconds();
    ClockPendingSince = MusicStart;
    UQuartzSubsystem* Quartz = GetWorld()->GetSubsystem<UQuartzSubsystem>();
    if (Quartz && GetWorld()->GetAudioDevice().IsValid())
    {
        ClockName = FName(*FString::Printf(TEXT("JXRhythm_%u_%u"), GetUniqueID(), ++RoundSerial));
        MusicClock = Quartz->CreateNewClock(this, ClockName, FQuartzClockSettings(), true);
    }
    if (MusicClock)
    {
        UQuartzClockHandle* Handle = MusicClock;
        MusicClock->SetBeatsPerMinute(this, FQuartzQuantizationBoundary(), FOnQuartzCommandEventBP(), Handle,
            static_cast<float>(Chart.BeatsPerMinute));
        FQuartzQuantizationBoundary Downbeat;
        Downbeat.Quantization = EQuartzCommandQuantization::Beat;
        Downbeat.bFireOnClockStart = true;
        Downbeat.bResetClockOnQueued = true;
        Downbeat.bResumeClockOnQueued = true;
        MusicAudio->PlayQuantized(this, Handle, Downbeat, FOnQuartzCommandEventBP());
    }
    else MusicAudio->Play();
    UE_LOG(LogJXRhythm, Display, TEXT("JXRhythm round started world=%s bpm=%.1f phrases=%d duration=%.3f offset=%.3f quartz=%d temporary=%d clock=%s"),
        *Entry.Destination.GetAssetName(), Chart.BeatsPerMinute, Chart.Phrases.Num(), RoundMusicEnd,
        Chart.FirstBeatSeconds, MusicClock != nullptr,
        bTemporary, *ClockName.ToString());
}

double AJXRhythmStage::GetMusicTime() const
{
    if (PauseStart > 0.0) return PausedMusicTime;
    if (MusicClock) return MusicClock->IsClockRunning(this) ? MusicClock->GetEstimatedRunTime(this) : PausedMusicTime;
    return MusicStart > 0.0 ? GetWorld()->GetTimeSeconds() - MusicStart : 0.0;
}

void AJXRhythmStage::ReturnToSelection()
{
    if (!bReady || SelectedIndex == INDEX_NONE) return;
    StopMusic();
    bTrackingPaused = bManuallyPaused = false;
    TrackingRecoveryHeld = HandsMissingTime = 0.f;
    AccentAudio->Stop();
    Battle.Reset();
    LastImpactGate = INDEX_NONE;
    bWaitingForBoss = false;
    ResetCrossingSamples();
    PortalViews->SetPlayerInDestination(false);
    bInDestination = false;
    SelectedIndex = INDEX_NONE;
    GazeCandidate = INDEX_NONE;
    GazeTime = 0.f;
    PortalViews->Clear();
    ApplyDoorLayout(false);
    for (int32 Index = 0; Index < Gates.Num(); ++Index)
    {
        SetGateVisible(Index, true);
        SetGateAperture(Index, Index, false);
        SetSongGateLabel(Index);
    }
    UpdateBattleVisuals();
    UE_LOG(LogJXRhythm, Display, TEXT("JXRhythm returned to selection"));
}

void AJXRhythmStage::LoseTracking()
{
    ResetCrossingSamples();
    bHeadTracking = false;
    CalibrationHeld = 0.f;
    TrackingRecoveryHeld = 0.f;
    if (SelectedIndex == INDEX_NONE && PreviewIndex != INDEX_NONE) SetPreview(INDEX_NONE);
    GazeCandidate = INDEX_NONE;
    GazeTime = 0.f;
    bPreviousTracked[0] = bPreviousTracked[1] = false;
    bIgnoreUntilRelease = true;
    bBothPinching = bSinglePinch = false;
    BothPinchTime = 0.f;
    if (SelectedIndex != INDEX_NONE && !IsTerminal(Battle.GetPhase()) && !bTrackingPaused)
    {
        bTrackingPaused = true;
        UpdatePauseState();
    }
}

void AJXRhythmStage::TogglePause()
{
    if (SelectedIndex == INDEX_NONE || bWaitingForBoss || IsTerminal(Battle.GetPhase())) return;
    bManuallyPaused = !bManuallyPaused;
    UpdatePauseState();
}

void AJXRhythmStage::UpdatePauseState()
{
    const bool bPause = bTrackingPaused || bManuallyPaused;
    const bool bWasPaused = PauseStart > 0.0;
    if (bPause == bWasPaused) return;
    const double Now = GetWorld()->GetTimeSeconds();
    UQuartzClockHandle* Handle = MusicClock;
    if (bPause)
    {
        ResetCrossingSamples();
        PausedMusicTime = GetMusicTime();
        PauseStart = Now;
        MusicAudio->SetPaused(true);
        GateCueAudio->Stop();
        if (Handle) Handle->PauseClock(this, Handle);
    }
    else
    {
        if (MusicStart > 0.0) MusicStart += Now - PauseStart;
        PauseStart = 0.0;
        if (Handle)
        {
            bQuartzResuming = true;
            ClockPendingSince = Now;
            Handle->ResumeClock(this, Handle);
        }
        MusicAudio->SetPaused(false);
    }
    bPreviousTracked[0] = bPreviousTracked[1] = false;
    UE_LOG(LogJXRhythm, Display, TEXT("JXRhythm %s music-time=%.3f tracking=%d"),
        bPause ? TEXT("paused") : TEXT("resumed"), GetMusicTime(), bTrackingPaused);
}

void AJXRhythmStage::UpdateHands(const FVector Palms[2], const FVector Velocities[2], const bool Tracked[2],
    const bool Pinching[2], float DeltaSeconds, bool bControllerTracked)
{
    const bool Left = Tracked[0] && Pinching[0];
    const bool Right = Tracked[1] && Pinching[1];
    const bool bOpenHand = (Tracked[0] && !Left) || (Tracked[1] && !Right);
    const bool bInputVisible = Tracked[0] || Tracked[1] || bControllerTracked;
    if (!bReady)
    {
        bCanCalibrateWithController = bControllerTracked;
        if (bHeadTracking && bOpenHand && CalibrationHeld >= CalibrationSeconds)
            InitializeStage(CalibrationEye, CalibrationForward);
        return;
    }
    if (bTrackingRequired && SelectedIndex != INDEX_NONE && !IsTerminal(Battle.GetPhase()))
    {
        HandsMissingTime = bInputVisible ? 0.f : HandsMissingTime + DeltaSeconds;
        if (!bTrackingPaused && HandsMissingTime > .30f)
        {
            bTrackingPaused = true;
            bIgnoreUntilRelease = true;
            bSinglePinch = bBothPinching = false;
            BothPinchTime = 0.f;
            UpdatePauseState();
        }
        if (bTrackingPaused)
        {
            TrackingRecoveryHeld = bHeadTracking && !Left && !Right && (bOpenHand || bControllerTracked)
                ? TrackingRecoveryHeld + FMath::Clamp(DeltaSeconds, 0.f, .10f) : 0.f;
            if (TrackingRecoveryHeld < RecoverySeconds) return;
            bTrackingPaused = false;
            TrackingRecoveryHeld = 0.f;
            bIgnoreUntilRelease = false;
            UpdatePauseState();
            return;
        }
    }
    if (Left && Right)
    {
        bBothPinching = true;
        BothPinchTime += DeltaSeconds;
        if (BothPinchTime >= .55f && !bIgnoreUntilRelease)
        {
            bIgnoreUntilRelease = true;
            ReturnToSelection();
        }
    }
    else if (Left || Right)
    {
        if (!bBothPinching && !bIgnoreUntilRelease && !bSinglePinch)
        {
            bSinglePinch = true;
            PinchPreviewIndex = PreviewIndex;
        }
    }
    else
    {
        if (bSinglePinch && !bBothPinching && !bIgnoreUntilRelease && bInputVisible &&
            (SelectedIndex != INDEX_NONE || PinchPreviewIndex == PreviewIndex)) Confirm();
        bSinglePinch = bBothPinching = bIgnoreUntilRelease = false;
        BothPinchTime = 0.f;
    }

    if (bManuallyPaused) return;
    TArray<FJXRhythmEvent> Events;
    Battle.Update(GetMusicTime(), Events);
    ApplyEvents(Events);
    if (Battle.CanStrike())
    {
        const FVector Target = GetBallPosition();
        const FVector Outward = GetStrikeDirection();
        for (int32 Hand = 0; Hand < 2; ++Hand)
        {
            if (!Tracked[Hand] || !bPreviousTracked[Hand] || Pinching[Hand] ||
                FVector::DotProduct(Velocities[Hand], Outward) < PalmSpeed) continue;
            const FVector Closest = FMath::ClosestPointOnSegment(Target, PreviousPalms[Hand], Palms[Hand]);
            if (FVector::DistSquared(Closest, Target) > FMath::Square(PalmReach)) continue;
            Strike();
            break;
        }
    }
    for (int32 Hand = 0; Hand < 2; ++Hand)
    {
        bPreviousTracked[Hand] = Tracked[Hand];
        PreviousPalms[Hand] = Palms[Hand];
    }
}

void AJXRhythmStage::DesktopStrike()
{
    Strike();
}

void AJXRhythmStage::Strike()
{
    if (bTrackingPaused || bManuallyPaused) return;
    TArray<FJXRhythmEvent> Events;
    const double Now = GetMusicTime();
    const bool bAccepted = Battle.TryStrike(Now, Events);
    ApplyEvents(Events);
    if (bAccepted)
    {
        double Alpha = Battle.GetStrikeFlightAlpha();
        const FFlightRoute& Inbound = GetInboundRoute(Alpha);
        Flight.Return = PlanRoute(Inbound.At(Alpha), Inbound.IsInDestination(Alpha),
            PortalViews->GetBattleBallOrigin(Flight.Gate), true, Flight.Gate);
        ++StrikeCount;
        if (Battle.IsLastStrikePrecise()) ++AccurateStrikes;
        UE_LOG(LogJXRhythm, Display, TEXT("JXRhythm palm return side=%s phrase=%d time=%.3f offset-ms=%.0f ball=%s"),
            GateNames[static_cast<int32>(Battle.GetSide())], Battle.GetPhraseNumber(),
            Now, Battle.GetLastStrikeOffsetSeconds() * 1000.0, *GetNameSafe(Ball));
    }
}

void AJXRhythmStage::ApplyEvents(const TArray<FJXRhythmEvent>& Events)
{
    for (const FJXRhythmEvent& Event : Events)
    {
        const TCHAR* Name = TEXT("");
        switch (Event.Type)
        {
        case EJXRhythmEvent::FirstCue: Name = TEXT("first cue"); break;
        case EJXRhythmEvent::FirstThrow: Name = TEXT("first throw"); break;
        case EJXRhythmEvent::ShellImpact: Name = TEXT("shell caught"); break;
        case EJXRhythmEvent::SecondCue: Name = TEXT("second cue"); break;
        case EJXRhythmEvent::SecondThrow: Name = TEXT("second throw same ball"); break;
        case EJXRhythmEvent::CoreImpact: Name = TEXT("core broken"); break;
        case EJXRhythmEvent::Miss: Name = TEXT("miss"); break;
        }
        const int32 Gate = static_cast<int32>(Event.Side);
        if (Event.Type == EJXRhythmEvent::FirstCue || Event.Type == EJXRhythmEvent::SecondCue)
        {
            const AJXRhythmLayout* Presentation = Layout ? Layout.Get() : GetDefault<AJXRhythmLayout>();
            const float CueGain = FMath::Clamp(Presentation->GateCueVolume, 0.f, 1.f);
            GateCueAudio->Stop();
            GateCueAudio->SetWorldLocation(GetGateCenter(Gate));
            GateCueAudio->SetVolumeMultiplier(CueGain);
            if (CueGain > 0.f) GateCueAudio->Play();
            ++GateCueCount;
        }
        if (Event.Type == EJXRhythmEvent::FirstThrow || Event.Type == EJXRhythmEvent::SecondThrow)
            AimFlight(Gate);
        if (Event.Type == EJXRhythmEvent::ShellImpact || Event.Type == EJXRhythmEvent::CoreImpact)
        {
            LastImpact = GetWorld()->GetTimeSeconds();
            LastImpactGate = Gate;
            bLastImpactBrokeCore = Event.Type == EJXRhythmEvent::CoreImpact;
            ++AccentCount;
            AccentAudio->Stop();
            AccentAudio->Play();
        }
        if (Event.Type == EJXRhythmEvent::FirstThrow || Event.Type == EJXRhythmEvent::SecondThrow
            || Event.Type == EJXRhythmEvent::ShellImpact || Event.Type == EJXRhythmEvent::CoreImpact)
            PortalViews->PrioritizeTransferView(Gate);
        if (Event.Type == EJXRhythmEvent::Miss) StopMusic();
        UE_LOG(LogJXRhythm, Display, TEXT("JXRhythm %s side=%s phrase=%d shared-accents=%d gate-cues=%d"), Name,
            GateNames[Gate], Event.PhraseNumber, AccentCount, GateCueCount);
    }
}

FVector AJXRhythmStage::FFlightRoute::At(double Alpha) const
{
    if (ApertureAlpha < 0.) return FMath::Lerp(Start, End, Alpha);
    if (Alpha <= ApertureAlpha) return FMath::Lerp(Start, Aperture, Alpha / ApertureAlpha);
    return FMath::Lerp(Aperture, End, (Alpha - ApertureAlpha) / (1. - ApertureAlpha));
}

bool AJXRhythmStage::FFlightRoute::IsInDestination(double Alpha) const
{
    return ApertureAlpha < 0. || Alpha < ApertureAlpha ? bStartsInDestination : !bStartsInDestination;
}

AJXRhythmStage::FFlightRoute AJXRhythmStage::PlanRoute(const FVector& From, bool bStartsInDestination,
    const FVector& To, bool bEndsInDestination, int32 Gate) const
{
    FFlightRoute Route{From, To};
    Route.bStartsInDestination = bStartsInDestination;
    if (bStartsInDestination == bEndsInDestination) return Route;

    Route.Aperture = GetInboundOrigin(static_cast<EJXRhythmSide>(Gate));
    const double FirstLeg = FVector::Dist(From, Route.Aperture);
    const double Length = FirstLeg + FVector::Dist(Route.Aperture, To);
    Route.ApertureAlpha = FMath::Clamp(FirstLeg / FMath::Max(Length, 1.), .001, .999);
    return Route;
}

const AJXRhythmStage::FFlightRoute& AJXRhythmStage::GetInboundRoute(double& Alpha) const
{
    if (Flight.RedirectAlpha < 0. || Alpha < Flight.RedirectAlpha) return Flight.Inbound;
    Alpha = (Alpha - Flight.RedirectAlpha) / (1. - Flight.RedirectAlpha);
    return Flight.Redirect;
}

void AJXRhythmStage::AimFlight(int32 Gate)
{
    Flight = {};
    Flight.Gate = Gate;
    const FVector Release = PortalViews->GetBattleBallOrigin(Gate);
    const FVector Aperture = GetInboundOrigin(static_cast<EJXRhythmSide>(Gate));
    const FVector Target = GetStrikePointFrom(ViewerEye, bInDestination ? Release : Aperture);
    Flight.Inbound = PlanRoute(Release, true, Target, bInDestination, Gate);
    if (const AActor* Boss = PortalViews->GetBossActor()) Flight.BossPosition = Boss->GetActorLocation();
    UE_LOG(LogJXRhythm, Display, TEXT("JXRhythm flight planned gate=%s inside=%d boss=%s release=%s through-aperture=%d aperture=%s target=%s arrival=%.3f"),
        GateNames[Gate], bInDestination, *Flight.BossPosition.ToCompactString(), *Release.ToCompactString(),
        HasActiveFlightAperture(), *Aperture.ToCompactString(), *Target.ToCompactString(), Battle.GetArrivalTime());
}

void AJXRhythmStage::RedirectFlightAfterCrossing()
{
    const EJXRhythmPhase Phase = Battle.GetPhase();
    if (Phase != EJXRhythmPhase::FirstInbound && Phase != EJXRhythmPhase::SecondInbound) return;
    const double Alpha = Battle.GetFlightAlpha();
    if (Flight.Gate == INDEX_NONE || Flight.RedirectAlpha >= 0. || Alpha <= 0. || Alpha >= .85) return;

    const FVector CurrentPoint = Flight.Inbound.At(Alpha);
    const bool bCurrentLayer = Flight.Inbound.IsInDestination(Alpha);
    const FVector AimOrigin = bInDestination ? PortalViews->GetBattleBallOrigin(Flight.Gate)
        : GetInboundOrigin(static_cast<EJXRhythmSide>(Flight.Gate));
    const FVector Target = GetStrikePointFrom(ViewerEye, AimOrigin);
    Flight.Redirect = PlanRoute(CurrentPoint, bCurrentLayer, Target, bInDestination, Flight.Gate);
    Flight.RedirectAlpha = Alpha;
    UE_LOG(LogJXRhythm, Display, TEXT("JXRhythm flight redirects from same point=%s new-zone=%s arrival=%.3f"),
        *CurrentPoint.ToCompactString(), *Target.ToCompactString(), Battle.GetArrivalTime());
}

FVector AJXRhythmStage::GetStrikePoint(EJXRhythmSide Side) const
{
    if (Flight.Gate == static_cast<int32>(Side)) return Flight.RedirectAlpha < 0. ? Flight.Inbound.End : Flight.Redirect.End;
    return GetStrikePointFrom(BattleEye, GetInboundOrigin(Side));
}

FVector AJXRhythmStage::GetStrikePointFrom(const FVector& Eye, const FVector& Origin) const
{
    const double Reach = Layout ? FMath::Clamp(Layout->ForwardReachCm, 38.f, 62.f) : 51.f;
    const float Height = Layout ? FMath::Clamp(Layout->StrikeHeightBelowEyeCm, 28.f, 57.f) : 40.f;
    const FVector Delta = Origin - Eye;
    FVector Aim = Delta.GetSafeNormal2D();
    if (Aim.IsNearlyZero()) Aim = ViewerForward.IsNearlyZero() ? StageForward : ViewerForward;
    return Eye + Aim * FMath::Min(Delta.Size2D() * .75, Reach) - FVector(0., 0., Height);
}

FVector AJXRhythmStage::GetInboundOrigin(EJXRhythmSide Side) const
{
    return GateOpenings[static_cast<int32>(Side)].Plane.GetLocation() - FVector(0., 0., 2.);
}

double AJXRhythmStage::GetGatePathCm(EJXRhythmSide Side) const
{
    const FVector Origin = GetInboundOrigin(Side);
    const FVector Release = PortalViews->GetPlannedBattleBallOrigin(static_cast<int32>(Side));
    return FVector::Dist(Release, Origin) + FVector::Dist(Origin, GetStrikePointFrom(BattleEye, Origin));
}

FVector AJXRhythmStage::GetActiveFlightOrigin() const { return Flight.Inbound.Start; }
FVector AJXRhythmStage::GetActiveFlightAperture() const { return Flight.Inbound.Aperture; }
FVector AJXRhythmStage::GetActiveFlightBossPosition() const { return Flight.BossPosition; }
bool AJXRhythmStage::HasActiveFlightAperture() const { return Flight.Inbound.ApertureAlpha >= 0.; }

FVector AJXRhythmStage::GetStrikeDirection() const
{
    double Alpha = Battle.GetFlightAlpha();
    const FFlightRoute& Route = GetInboundRoute(Alpha);
    const int32 Gate = static_cast<int32>(Battle.GetSide());
    const FVector To = Route.IsInDestination(Alpha) ? PortalViews->GetBattleBallOrigin(Gate)
        : GetInboundOrigin(Battle.GetSide());
    return (To - Route.At(Alpha)).GetSafeNormal();
}

FVector AJXRhythmStage::GetBallPosition() const
{
    double Alpha = Battle.GetFlightAlpha();
    if (IsReturning(Battle.GetPhase())) return Flight.Return.At(Alpha);
    const FFlightRoute& Route = GetInboundRoute(Alpha);
    return Route.At(Alpha);
}

int32 AJXRhythmStage::GetHighlightedGate() const
{
    if (SelectedIndex == INDEX_NONE || bWaitingForBoss || bTrackingPaused || bManuallyPaused)
        return INDEX_NONE;

    const EJXRhythmPhase Phase = Battle.GetPhase();
    if (Phase == EJXRhythmPhase::Idle || IsTerminal(Phase)) return INDEX_NONE;
    return static_cast<int32>(Phase == EJXRhythmPhase::BossTurn || Phase == EJXRhythmPhase::PhraseBreak
        ? Battle.GetNextSide() : Battle.GetSide());
}

void AJXRhythmStage::UpdateBattleVisuals()
{
    const EJXRhythmPhase Phase = Battle.GetPhase();
    const bool bSuspended = bTrackingPaused || bManuallyPaused;
    const bool bBallVisible = Battle.IsBallVisible() && !bTrackingPaused;
    const bool bStrikeNow = Battle.CanStrike() && !bSuspended;
    Ball->SetVisibility(bBallVisible);
    double PathAlpha = Battle.GetFlightAlpha();
    const FFlightRoute& BallRoute = IsReturning(Phase) ? Flight.Return : GetInboundRoute(PathAlpha);
    const bool bBallInDestination = BallRoute.IsInDestination(PathAlpha);
    if (bBallVisible)
    {
        Ball->SetWorldLocation(BallRoute.At(PathAlpha));
        Ball->SetWorldScale3D(FVector(bStrikeNow ? .166 : .145));
        if (Ball->bVisibleInSceneCaptureOnly != (bBallInDestination != bInDestination))
            PortalViews->PrioritizeTransferView(Flight.Gate);
    }
    PortalViews->SetBattleFlightPrimitive(bBallVisible ? Ball.Get() : nullptr, bBallInDestination);

    const AJXRhythmLayout* Presentation = Layout ? Layout.Get() : GetDefault<AJXRhythmLayout>();
    const float TrailSeconds = FMath::Clamp(Presentation->ReturnTrailSeconds, .12f, .45f);
    const double ImpactAge = GetWorld()->GetTimeSeconds() - LastImpact;
    const bool bReturning = IsReturning(Phase) && !bSuspended;
    const bool bImpactTrail = !bSuspended && LastImpactGate != INDEX_NONE && ImpactAge < TrailSeconds;
    const bool bInbound = Phase == EJXRhythmPhase::FirstInbound || Phase == EJXRhythmPhase::SecondInbound;
    const bool bLead = Phase == EJXRhythmPhase::FirstLead || Phase == EJXRhythmPhase::SecondLead;
    const bool bGuideVisible = !bSuspended && bInbound && Battle.GetFlightAlpha() >= .62
        && BallRoute.IsInDestination(1.) == bInDestination;
    for (int32 Index = 0; Index < StrikeGuides.Num(); ++Index)
    {
        UStaticMeshComponent* Guide = StrikeGuides[Index];
        Guide->SetVisibility(bGuideVisible);
        if (!bGuideVisible) continue;

        const double Approach = FMath::GetMappedRangeValueClamped(FVector2D(.62, 1.0), FVector2D(20.0, 12.0),
            Battle.GetFlightAlpha());
        const FVector Axis = Index < 2 ? BattleFrame.GetUnitAxis(EAxis::Y) : FVector::UpVector;
        Guide->SetWorldLocation(GetStrikePoint(Battle.GetSide()) + Axis * (Index % 2 == 0 ? 1. : -1.)
            * (bStrikeNow ? 9. : Approach));
        Guide->SetWorldScale3D(FVector(bStrikeNow ? .042 : .024));
    }

    if (bReturning || bImpactTrail)
    {
        const double HeadAlpha = bReturning ? Battle.GetFlightAlpha() : 1.;
        const double Strength = bReturning ? 1.0 : FMath::Square(1.0 - ImpactAge / TrailSeconds);
        for (int32 Index = 0; Index < Trail.Num(); ++Index)
        {
            UStaticMeshComponent* Segment = Trail[Index];
            const double StartAlpha = HeadAlpha * (1. - (Index + 1.) / Trail.Num());
            const double EndAlpha = HeadAlpha * (1. - static_cast<double>(Index) / Trail.Num());
            const FVector Start = Flight.Return.At(StartAlpha);
            const FVector End = Flight.Return.At(EndAlpha);
            const FVector Travel = End - Start;
            const double SegmentLength = Travel.Size();
            const bool bVisible = SegmentLength >= 2. && Strength > .05
                && Flight.Return.IsInDestination((StartAlpha + EndAlpha) * .5) == bInDestination;
            Segment->SetVisibility(bVisible);
            if (!bVisible) continue;

            Segment->SetWorldLocation((Start + End) * .5);
            Segment->SetWorldRotation(FRotationMatrix::MakeFromX(Travel.GetSafeNormal()).ToQuat());
            const double Thickness = .033 * FMath::Lerp(.37, 1.0, Strength) * (1.0 - Index * .13);
            Segment->SetWorldScale3D(FVector(SegmentLength * .0094, Thickness, Thickness));
        }
    }
    else
    {
        for (UStaticMeshComponent* Segment : Trail) Segment->SetVisibility(false);
    }
    if (SelectedIndex == INDEX_NONE) return;

    const bool bChangingGate = Phase == EJXRhythmPhase::BossTurn || Phase == EJXRhythmPhase::PhraseBreak;
    const int32 HighlightedGate = GetHighlightedGate();
    const double Beat = Battle.GetBeatPosition();
    const float BeatGlow = static_cast<float>(1.0 - FMath::Clamp((Beat - FMath::FloorToDouble(Beat)) * 4.0, 0.0, 1.0));
    const float HighlightStrength = FMath::Clamp(Presentation->GateHighlightStrength, .5f, 1.5f);
    const float ImpactFlash = bImpactTrail ? static_cast<float>((1.0 - ImpactAge / TrailSeconds) * .50) : 0.f;
    const float TargetGain = bStrikeNow ? 4.25f : (bLead || bInbound) ? 3.20f + .35f * BeatGlow : 2.15f;
    const FLinearColor Color = GetEntry(SelectedIndex).Color;
    for (int32 Index = 0; Index < GateCount; ++Index)
    {
        const bool bTarget = Index == HighlightedGate;
        const float Gain = .72f + (bTarget ? TargetGain * HighlightStrength : 0.f) +
            (Index == LastImpactGate ? ImpactFlash : 0.f);
        PortalViews->SetRim(Index, Color * Gain);
        GateMaterials[Index]->SetVectorParameterValue(TEXT("PortalRim"), Color * Gain);
        Gates[Index]->Light->SetIntensity(Gain * 105.f);
        const FColor LabelColor = bTarget ? FColor(255, 243, 210) : FColor(165, 177, 189);
        if (Gates[Index]->Label && Gates[Index]->Label->TextRenderColor != LabelColor)
            Gates[Index]->Label->SetTextRenderColor(LabelColor);
    }
    if (bWaitingForBoss) return;

    FJXRhythmBossPose Pose;
    Pose.GatePosition = static_cast<float>(static_cast<int32>(Battle.GetSide()) - CityGate);
    Pose.FromGate = static_cast<int32>(Battle.GetSide());
    Pose.ToGate = Pose.FromGate;
    const float PhaseAlpha = static_cast<float>(Battle.GetPhaseAlpha());
    if (bChangingGate)
    {
        Pose.ToGate = static_cast<int32>(Battle.GetNextSide());
        Pose.TravelAlpha = FMath::SmoothStep(0.f, 1.f, PhaseAlpha);
        const float NextPosition = static_cast<float>(static_cast<int32>(Battle.GetNextSide()) - CityGate);
        Pose.GatePosition = FMath::Lerp(Pose.GatePosition, NextPosition, Pose.TravelAlpha);
    }
    Pose.bHoldingBall = Phase == EJXRhythmPhase::BossTurn || bLead;
    Pose.TransferGate = static_cast<int32>(Battle.GetSide());
    if (Phase == EJXRhythmPhase::BossTurn)
    {
        Pose.HeldBallLiftCm = 14.f * FMath::Sin(PI * PhaseAlpha);
        Pose.TransferBlend = 1.f - FMath::SmoothStep(0.f, .20f, static_cast<float>(Battle.GetPhaseElapsedSeconds()));
    }
    else if (bLead)
    {
        Pose.HeldBallLiftCm = -8.f * PhaseAlpha;
        const float TimeToThrow = static_cast<float>(FMath::Max(0.0, Battle.GetThrowTime() - GetMusicTime()));
        Pose.TransferBlend = 1.f - FMath::SmoothStep(0.f, .28f, TimeToThrow);
    }
    const float Facing = Pose.GatePosition < -.2f ? -1.f : Pose.GatePosition > .2f ? 1.f : .6f;
    Pose.Windup = Facing * (bLead ? .25f + .75f * PhaseAlpha : bInbound ? .4f * (1.f - PhaseAlpha) : 0.f);
    Pose.ResponseStrength = FMath::Clamp(Presentation->BossResponseStrength, 0.f, 1.5f);
    Pose.bCoreExposed = Battle.IsCoreExposed();
    Pose.bDefeated = Phase == EJXRhythmPhase::Won;
    if (!bSuspended && LastImpactGate != INDEX_NONE)
    {
        if (bLastImpactBrokeCore && ImpactAge < .34)
        {
            Pose.CoreBreak = static_cast<float>(ImpactAge / .34);
            Pose.RecoilCm = 37.f * (1.f - Pose.CoreBreak) * Pose.ResponseStrength;
        }
        else if (!bLastImpactBrokeCore && ImpactAge < .22)
        {
            Pose.ArmorPulse = static_cast<float>(1.0 - ImpactAge / .22);
            Pose.RecoilCm = 19.f * Pose.ArmorPulse * Pose.ResponseStrength;
        }
    }
    PortalViews->SetBossPose(Pose, Ball->GetMaterial(0));
}

void AJXRhythmStage::UpdateInstructions()
{
    FString Prompt;
    FString Progress;
    FColor StatusColor(220, 235, 251);
    if (SelectedIndex == INDEX_NONE)
    {
        Progress = TEXT("CHOOSE ONE OF THREE SONGS");
        if (PreviewIndex == INDEX_NONE) Prompt = TEXT("LOOK AT A GATE TO LISTEN");
        else Prompt = TEXT("PINCH AND RELEASE / E TO CONFIRM");
        if (PreviewIndex != INDEX_NONE)
        {
            const FWorldEntry Entry = GetEntry(PreviewIndex);
            const FString TrackName = GetSongName(PreviewIndex, Entry);
            Progress = FString::Printf(TEXT("%s  /  %s"), *Entry.DisplayName.ToString(), *TrackName);
            StatusColor = FMath::Lerp(FLinearColor::White, Entry.Color, .55f).ToFColor(true);
        }
    }
    else
    {
        const FWorldEntry Entry = GetEntry(SelectedIndex);
        Progress = Battle.GetPhraseCount()
            ? FString::Printf(TEXT("%s   /   %s   /   EXCHANGE %d OF %d"), *Entry.DisplayName.ToString(),
                bInDestination ? TEXT("INSIDE") : TEXT("REALITY"),
                Battle.GetPhraseNumber(), Battle.GetPhraseCount())
            : Entry.DisplayName.ToString();
        StatusColor = FMath::Lerp(FLinearColor::White, Entry.Color, .55f).ToFColor(true);
        if (bTrackingPaused) Prompt = TEXT("TRACKING PAUSED\nLOOK FORWARD AND SHOW AN OPEN HAND");
        else if (bManuallyPaused) Prompt = TEXT("PAUSED\nP OR E TO RESUME   /   R FOR GATES");
        else if (bWaitingForBoss) Prompt = TEXT("OPENING THREE GATES TO THE SAME WORLD");
        else
        {
            const TCHAR* Gate = GateNames[static_cast<int32>(Battle.GetSide())];
            switch (Battle.GetPhase())
            {
            case EJXRhythmPhase::CountIn:
                Prompt = FString::Printf(TEXT("WATCH %s\n%s"), Gate, bTraversalHasValidBounds
                    ? TEXT("STAY HERE OR WALK THROUGH A GATE") : TEXT("STAY HERE. SWING WHEN THE MARKERS CLOSE"));
                break;
            case EJXRhythmPhase::FirstLead:
                Prompt = FString::Printf(TEXT("FIRST RETURN   /   WATCH %s"), Gate);
                break;
            case EJXRhythmPhase::SecondLead:
                Prompt = FString::Printf(TEXT("CORE RETURN   /   WATCH %s"), Gate);
                break;
            case EJXRhythmPhase::FirstInbound:
            case EJXRhythmPhase::SecondInbound:
                Prompt = FString::Printf(TEXT("%s   /   %s"), Gate, Battle.CanStrike() ? TEXT("SWING NOW")
                    : Battle.IsCoreExposed() ? TEXT("CORE OPEN  /  WAIT FOR BEAT") : TEXT("WAIT FOR BEAT"));
                break;
            case EJXRhythmPhase::FirstReturn:
            case EJXRhythmPhase::SecondReturn:
                Prompt = Battle.IsLastStrikePrecise() ? TEXT("ON BEAT")
                    : Battle.GetLastStrikeOffsetSeconds() < 0.0 ? TEXT("HIT  /  EARLY") : TEXT("HIT  /  LATE");
                break;
            case EJXRhythmPhase::BossTurn:
                Prompt = FString::Printf(TEXT("ARMOR BLOCKED   /   WATCH %s"),
                    GateNames[static_cast<int32>(Battle.GetNextSide())]);
                break;
            case EJXRhythmPhase::PhraseBreak:
                Prompt = FString::Printf(TEXT("CORE CRACKED %d / %d   |   NEXT %s"), Battle.GetCompletedPhraseCount(),
                    Battle.GetPhraseCount(), GateNames[static_cast<int32>(Battle.GetNextSide())]);
                break;
            case EJXRhythmPhase::Won:
                Progress = FString::Printf(TEXT("WORLD RESTORED   /   %d OF %d ON BEAT"), AccurateStrikes, StrikeCount);
                Prompt = TEXT("PINCH / E TO RETRY   BOTH PINCH / R FOR GATES");
                break;
            case EJXRhythmPhase::Missed:
                Prompt = FString::Printf(TEXT("MISSED THE %s RETURN\nPINCH / E TO RESTART SONG   BOTH PINCH / R FOR SONGS"), Gate);
                break;
            default: break;
            }
        }
    }
    const FText Text = FText::FromString(Prompt);
    if (!Instructions->Text.EqualTo(Text)) Instructions->SetText(Text);
    const FText StatusText = FText::FromString(Progress);
    if (!Status->Text.EqualTo(StatusText)) Status->SetText(StatusText);
    Status->SetTextRenderColor(StatusColor);
}

bool AJXRhythmStage::HasBoss() const
{
    return IsValid(PortalViews->GetBossActor());
}

FString AJXRhythmStage::GetDesktopPrompt() const
{
    if (bEntryInvalid) return TEXT("MUSIC STAGE NEEDS ITS SAVED LAYOUT AND PORTALS");
    if (!bReady) return TEXT("LOADING THE MUSIC STAGE");
    FString Prompt = Instructions->Text.ToString();
    Prompt.ReplaceInline(TEXT("\n"), TEXT("   /   "));
    return Status->Text.ToString() + TEXT("   |   ") + Prompt;
}

int32 AJXRhythmStage::GetBossViewCount() const
{
    int32 Count = 0;
    for (int32 Index = 0; Index < GateCount; ++Index)
        Count += PortalViews->GetCaptureRequestCount(Index) > 0 ? 1 : 0;
    return Count;
}

void AJXRhythmStage::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    APlayerController* PC = GetWorld()->GetFirstPlayerController();
    const AJXDesktopCharacter* Player = PC ? Cast<AJXDesktopCharacter>(PC->GetPawn()) : nullptr;
    const bool bSyntheticBoot = FParse::Param(FCommandLine::Get(), TEXT("JXRhythmSmokeXRBoot"));
    if (Player && !Player->UsesTrackedXR())
    {
        const FVector Eye = Player->Camera->GetComponentLocation();
        const FVector Forward = Player->Camera->GetForwardVector();
        if (bReady ? !bSyntheticGaze : !bSyntheticBoot) UpdateGaze(Eye, Forward, DeltaSeconds);
        if (bReady) SampleDesktopTraversal(Eye, Forward);
    }
    if (!bReady) return;

    const double Now = GetWorld()->GetTimeSeconds();
    if (PreviewEnd > 0.0 && Now >= PreviewEnd)
    {
        PreviewAudio->Stop();
        PreviewEnd = 0.0;
    }
    if (bWaitingForBoss && !bTrackingPaused)
    {
        if (PortalViews->IsReady()) StartRound();
        else if (PortalViews->HasFailed() || Now - WaitingSince > 45.0)
        {
            UE_LOG(LogJXRhythm, Error, TEXT("JXRhythm boss view load failed"));
            ReturnToSelection();
        }
    }
    if (PauseStart <= 0.0 && MusicClock && MusicClock->IsClockRunning(this)) bQuartzResuming = false;
    if (PauseStart <= 0.0 && MusicClock && !MusicClock->IsClockRunning(this) && Now - ClockPendingSince > .65)
    {
        const double StartAt = bQuartzResuming ? PausedMusicTime : 0.0;
        UE_LOG(LogJXRhythm, Warning, TEXT("JXRhythm Quartz unavailable, resuming at %.3f on the game clock"), StartAt);
        StopMusic();
        MusicStart = Now - StartAt;
        MusicAudio->Play(static_cast<float>(StartAt));
    }

    TArray<FJXRhythmEvent> Events;
    Battle.Update(GetMusicTime(), Events);
    ApplyEvents(Events);
    UpdateBattleVisuals();
    if (Battle.GetPhase() == EJXRhythmPhase::Won && MusicStart > 0.0 && GetMusicTime() >= RoundMusicEnd)
    {
        UE_LOG(LogJXRhythm, Display, TEXT("JXRhythm outro complete time=%.3f target=%.3f"), GetMusicTime(), RoundMusicEnd);
        StopMusic();
    }
    UpdateInstructions();
}

void AJXRhythmStage::EndPlay(EEndPlayReason::Type Reason)
{
    StopMusic();
    PreviewAudio->Stop();
    AccentAudio->Stop();
    PortalViews->Clear();
    Super::EndPlay(Reason);
}
