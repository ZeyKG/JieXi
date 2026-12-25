#include "JXXRCharacter.h"
#include "JXRhythmStage.h"
#include "BWBallEmitter.h"
#include "BWEnergyBall.h"
#include "JXHealthBarComponent.h"
#include "JXHandTracking.h"
#include "JXOpenXR.h"
#include "JXPortal.h"
#include "JXRepairNode.h"
#include "JXSeamlessWorld.h"
#include "JXStabilityCore.h"
#include "Camera/CameraComponent.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/LocalPlayer.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HeadMountedDisplayFunctionLibrary.h"
#include "IXRTrackingSystem.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "MotionControllerComponent.h"
#include "UObject/ConstructorHelpers.h"
#if WITH_JX_PICO_ROOM_SCENE
#include "Engine/GameInstance.h"
#include "JXPicoSceneSource.h"
#endif

namespace
{
    bool IsVisibleLevelActor(const AActor* Actor)
    {
        return IsValid(Actor) && Actor->GetLevel() && Actor->GetLevel()->bIsVisible;
    }

    bool IsInHub(const AJXSeamlessWorld* Streaming)
    {
        return IsValid(Streaming) && !Streaming->WorldMaps.IsEmpty() && Streaming->GetActiveMap() == Streaming->WorldMaps[0];
    }

    bool PassesThroughOpening(const FVector& Before, const FVector& After, const FVector& Extent)
    {
        constexpr double CrossingMargin = 7.;
        if (Before.X * After.X >= 0. || FMath::Abs(Before.X) < CrossingMargin || FMath::Abs(After.X) < CrossingMargin)
            return false;
        const FVector Intersection = FMath::Lerp(Before, After, Before.X / (Before.X - After.X));
        const double Across = Intersection.Y / FMath::Max(1., Extent.Y);
        const double Height = Intersection.Z / FMath::Max(1., Extent.Z);
        return Across*Across + Height*Height <= 1.;
    }
}

AJXXRCharacter::AJXXRCharacter()
{
    bUseControllerRotationYaw = false;
    GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    GetCharacterMovement()->DefaultLandMovementMode = MOVE_None;

    TrackingOrigin = CreateDefaultSubobject<USceneComponent>(TEXT("TrackingOrigin"));
    TrackingOrigin->SetupAttachment(GetRootComponent());
    Camera->SetupAttachment(TrackingOrigin);
    Camera->SetRelativeLocation(FVector::ZeroVector);
    Camera->bUsePawnControlRotation = false;
    Camera->bLockToHmd = true;

    LeftController = CreateDefaultSubobject<UMotionControllerComponent>(TEXT("LeftController"));
    LeftController->SetupAttachment(TrackingOrigin);
    LeftController->SetTrackingMotionSource(TEXT("LeftGrip"));
    RightController = CreateDefaultSubobject<UMotionControllerComponent>(TEXT("RightController"));
    RightController->SetupAttachment(TrackingOrigin);
    RightController->SetTrackingMotionSource(TEXT("RightGrip"));
    SimulatedHand->SetupAttachment(TrackingOrigin);
    SimulatedHand->SetRelativeLocation(FVector::ZeroVector);
    SimulatedLeftHand->SetupAttachment(TrackingOrigin);
    SimulatedLeftHand->SetRelativeLocation(FVector::ZeroVector);
    HandMarker->SetHiddenInGame(true);
    LeftHandMarker->SetHiddenInGame(true);

    TrackedBody = CreateDefaultSubobject<UCapsuleComponent>(TEXT("TrackedBody"));
    TrackedBody->SetupAttachment(TrackingOrigin);
    TrackedBody->InitCapsuleSize(25.f, 48.f);
    TrackedBody->SetCollisionObjectType(ECC_Pawn);
    TrackedBody->SetCollisionResponseToAllChannels(ECR_Ignore);
    TrackedBody->SetCollisionResponseToChannel(ECC_WorldDynamic, ECR_Block);
    TrackedBody->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    TrackedBody->SetGenerateOverlapEvents(false);

    Instructions = CreateDefaultSubobject<UTextRenderComponent>(TEXT("XRInstructions"));
    Instructions->SetupAttachment(Camera);
    Instructions->SetRelativeLocation(FVector(110.f, 0.f, -32.f));
    Instructions->SetRelativeRotation(FRotator(0.f, 180.f, 0.f));
    Instructions->SetHorizontalAlignment(EHTA_Center);
    Instructions->SetWorldSize(2.5f);
    Instructions->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    ObstacleMarkPoint = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("ObstacleMarkPoint"));
    ObstacleMarkPoint->SetupAttachment(TrackingOrigin);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> MarkerSphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    ObstacleMarkPoint->SetStaticMesh(MarkerSphere.Object);
    ObstacleMarkPoint->SetRelativeScale3D(FVector(.065));
    ObstacleMarkPoint->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    ObstacleMarkPoint->SetGenerateOverlapEvents(false);
    ObstacleMarkPoint->SetCastShadow(false);
    ObstacleMarkPoint->SetHiddenInGame(true);
    ShieldDisplay->SetRelativeLocation(FVector(100.f, -27.f, -21.f));

    static ConstructorHelpers::FObjectFinder<UInputAction> LeftAction(TEXT("/Game/BetweenWorlds/Input/IA_JX_LeftGrab"));
    static ConstructorHelpers::FObjectFinder<UInputAction> RightAction(TEXT("/Game/BetweenWorlds/Input/IA_JX_RightGrab"));
    static ConstructorHelpers::FObjectFinder<UInputAction> ConfirmActionAsset(TEXT("/Game/BetweenWorlds/Input/IA_JX_Confirm"));
    LeftGrab = LeftAction.Object;
    RightGrab = RightAction.Object;
    Confirm = ConfirmActionAsset.Object;
}

void AJXXRCharacter::BeginPlay()
{
    Super::BeginPlay();
    GetCharacterMovement()->DisableMovement();
    TrackingOrigin->SetRelativeLocation(FVector(0.f, 0.f, -GetCapsuleComponent()->GetScaledCapsuleHalfHeight()));
    UHeadMountedDisplayFunctionLibrary::SetTrackingOrigin(EHMDTrackingOrigin::LocalFloor);
    if (TActorIterator<AJXSeamlessWorld> It{GetWorld()}; It)
    {
        Streaming = *It;
        Streaming->OnSwitchFinished.AddUniqueDynamic(this, &AJXXRCharacter::OnLevelSwitched);
    }
    bTestMode = FParse::Param(FCommandLine::Get(), TEXT("JXXRCheck"));
    RoomOriginRevision = JXOpenXR::GetRoomOriginRevision();
    UE_LOG(LogTemp, Display, TEXT("JX XR: persistent XR player spawned (check=%d)"), bTestMode);
    SetPrompt(TEXT("WAITING FOR HEAD TRACKING"));
}

void AJXXRCharacter::EndPlay(EEndPlayReason::Type Reason)
{
    JXOpenXR::ShowPassthrough(false);
    MRScene.Restore();
    RoomObstacles.Clear();
    if (IsValid(Streaming)) Streaming->OnSwitchFinished.RemoveAll(this);
    Super::EndPlay(Reason);
}

void AJXXRCharacter::PawnClientRestart()
{
    Super::PawnClientRestart();
#if PLATFORM_ANDROID
    if (FPlatformMisc::GetDeviceMake() != TEXT("HTC") && FPlatformMisc::GetDeviceModel() != TEXT("VIVE Focus 3")) return;
    const APlayerController* PC = Cast<APlayerController>(GetController());
    UEnhancedInputLocalPlayerSubsystem* Input = PC ? ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(PC->GetLocalPlayer()) : nullptr;
    if (!Input) return;
    const UInputMappingContext* Focus = LoadObject<UInputMappingContext>(nullptr,
        TEXT("/Game/BetweenWorlds/Input/IMC_JX_Focus3.IMC_JX_Focus3"));
    if (!Focus) return;
    const bool bWasActive = Input->HasMappingContext(Focus);
    if (!bWasActive) Input->AddMappingContext(Focus, 10);
    UE_LOG(LogTemp, Display, TEXT("JX obstacles: Focus 3 mapping active=%d previously=%d"), Input->HasMappingContext(Focus), bWasActive);
#endif
}

void AJXXRCharacter::SetupPlayerInputComponent(UInputComponent* Input)
{
    UEnhancedInputComponent* Enhanced = Cast<UEnhancedInputComponent>(Input);
    if (!Enhanced || !LeftGrab || !RightGrab || !Confirm)
    {
        UE_LOG(LogTemp, Error, TEXT("JX XR: input actions or Enhanced Input component missing"));
        return;
    }
    Enhanced->BindAction(LeftGrab, ETriggerEvent::Started, this, &AJXXRCharacter::ControllerGrab, 0);
    Enhanced->BindAction(RightGrab, ETriggerEvent::Started, this, &AJXXRCharacter::ControllerGrab, 1);
    Enhanced->BindAction(LeftGrab, ETriggerEvent::Completed, this, &AJXXRCharacter::ControllerRelease, 0, true);
    Enhanced->BindAction(RightGrab, ETriggerEvent::Completed, this, &AJXXRCharacter::ControllerRelease, 1, true);
    Enhanced->BindAction(LeftGrab, ETriggerEvent::Canceled, this, &AJXXRCharacter::ControllerRelease, 0, false);
    Enhanced->BindAction(RightGrab, ETriggerEvent::Canceled, this, &AJXXRCharacter::ControllerRelease, 1, false);
    Enhanced->BindAction(Confirm, ETriggerEvent::Started, this, &AJXXRCharacter::ConfirmAction);
}

USceneComponent* AJXXRCharacter::GetHandAnchor(int32 Index) const
{
    return Index == 0 ? SimulatedLeftHand.Get() : SimulatedHand.Get();
}

bool AJXXRCharacter::UpdateTrackedPose(float DeltaSeconds)
{
    IXRTrackingSystem* XR = GEngine ? GEngine->XRSystem.Get() : nullptr;
    FQuat Orientation;
    FVector Position;
    bool bUsesFocus = false;
    bool bHasFocus = false;
    UHeadMountedDisplayFunctionLibrary::GetVRFocusState(bUsesFocus, bHasFocus);
    if (!XR || (bUsesFocus && !bHasFocus) ||
        !XR->IsTracking(IXRTrackingSystem::HMDDeviceId) ||
        !XR->GetCurrentPose(IXRTrackingSystem::HMDDeviceId, Orientation, Position))
        return false;

    if (!bCalibrated)
    {
        // Align the authored hub to the player's initial feet and heading.
        // The same origin serves all four streaming levels.
        const FRotator Heading(0.f, GetActorRotation().Yaw - Orientation.Rotator().Yaw, 0.f);
        const FVector ForwardOffset = Heading.RotateVector(FVector(Position.X, Position.Y, 0.f));
        TrackingOrigin->SetWorldRotation(Heading);
        TrackingOrigin->AddWorldOffset(-ForwardOffset);
        if (XR->GetTrackingOrigin() == EHMDTrackingOrigin::Local)
            TrackingOrigin->AddWorldOffset(FVector(0.f, 0.f, 160.f - Position.Z));
        RoomCenter = GetActorLocation();
        bCalibrated = true;
        UE_LOG(LogTemp, Display, TEXT("JX XR: origin calibrated (tracking origin=%d)"), XR->GetTrackingOrigin());
    }
    HeadLocation = TrackingOrigin->GetComponentTransform().TransformPosition(Position);
    HeadForward = TrackingOrigin->GetComponentQuat().RotateVector(Orientation.GetForwardVector());
    TrackedBody->SetWorldLocation(GetTrackedBodyAim() - FVector(0.f, 0.f, 24.f));
    const bool bBodyEnabled = !IsCombatPaused() && IsValid(Streaming) && Streaming->IsReady() && !IsInHub(Streaming);
    TrackedBody->SetCollisionEnabled(bBodyEnabled ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision);
    return true;
}

void AJXXRCharacter::UpdateHands(float DeltaSeconds)
{
    bool Pressed[2] = {};
    bool Released[2] = {};
    const FTransform Origin = TrackingOrigin->GetComponentTransform();
    for (int32 Index = 0; Index < 2; ++Index)
    {
        UMotionControllerComponent* MotionController = Index == 0 ? LeftController.Get() : RightController.Get();
        JXHandTracking::FSample Hand;
        const bool bBare = JXHandTracking::Sample(this, Index == 0 ? EControllerHand::Left : EControllerHand::Right, Origin, Hand);
        const bool bTracked = bBare || MotionController->IsTracked();
        const FVector Current = bBare ? Hand.PalmLocation : MotionController->GetComponentLocation();
        FHandState& State = Hands[Index];
        const bool bContinuous = bTracked && State.bTracked && bBare == State.bBareHand;
        if (!bContinuous && State.bPressed) ReleaseGrab(Index, false);
        if (bContinuous && DeltaSeconds > UE_SMALL_NUMBER)
        {
            const FVector Velocity = (Current - State.Position) / DeltaSeconds;
            State.Velocity = FMath::VInterpTo(State.Velocity, Velocity.GetClampedToMaxSize(1100.f), DeltaSeconds, 24.f);
        }
        else State.Velocity = FVector::ZeroVector;
        if (State.bTracked != bTracked || State.bBareHand != bBare)
        {
            UE_LOG(LogTemp, Display, TEXT("JX XR: %s hand tracked=%d bare=%d"), Index == 0 ? TEXT("left") : TEXT("right"), bTracked, bBare);
            if (Index == 1 && bTracked && !bBare && GEngine && GEngine->XRSystem.IsValid())
            {
                FString Profile;
                if (GEngine->XRSystem->GetCurrentInteractionProfile(EControllerHand::Right, Profile))
                    UE_LOG(LogTemp, Display, TEXT("JX XR: right controller profile=%s"), *Profile);
            }
        }
        const bool bPinching = bBare && JXHandTracking::IsPinching(Hand, State.bPinching && bContinuous);
        Pressed[Index] = bContinuous && bPinching && !State.bPinching;
        Released[Index] = bContinuous && !bPinching && State.bPinching;
        State.bPinching = bPinching;
        State.bBareHand = bBare;
        State.Position = Current;
        State.bTracked = bTracked;
        if (bTracked) GetHandAnchor(Index)->SetWorldLocationAndRotation(Current,
            bBare ? Hand.PalmRotation : MotionController->GetComponentQuat());
    }
    if (AJXRhythmStage* Rhythm = AJXRhythmStage::Find(GetWorld()))
    {
        const FVector Palms[] = {Hands[0].Position, Hands[1].Position};
        const FVector Velocities[] = {Hands[0].Velocity, Hands[1].Velocity};
        const bool Tracked[] = {Hands[0].bBareHand && Hands[0].bTracked, Hands[1].bBareHand && Hands[1].bTracked};
        const bool Pinching[] = {Hands[0].bPinching, Hands[1].bPinching};
        const bool bControllerTracked = (Hands[0].bTracked && !Hands[0].bBareHand) ||
            (Hands[1].bTracked && !Hands[1].bBareHand);
        Rhythm->UpdateHands(Palms, Velocities, Tracked, Pinching, DeltaSeconds, bControllerTracked);
        return;
    }
    for (int32 Index = 0; Index < 2; ++Index)
    {
        if (Released[Index]) ReleaseGrab(Index, true);
        if (!Pressed[Index]) continue;
        if (Index == 1 && bShowingHubCamera)
        {
            UE_LOG(LogTemp, Display, TEXT("JX obstacles: right pinch pressed"));
            MarkObstacle(Hands[Index].Position);
        }
        else PressGrab(Index);
    }
}

bool AJXXRCharacter::CanReceiveIncomingBall() const
{
    if (AJXRhythmStage::IsRhythmWorld(GetWorld())) return false;
    return bPoseValid && (Hands[0].bTracked || Hands[1].bTracked) &&
        IsValid(Streaming) && Streaming->IsReady() && !IsInHub(Streaming);
}

FVector AJXXRCharacter::GetTrackedBodyAim() const
{
    return HeadLocation - FVector(0.f, 0.f, 34.f);
}

bool AJXXRCharacter::CanUseRhythmGate(const FVector& Eye, const FVector& Gate, const FVector& GateNormal) const
{
    if (!bPoseValid || !RoomBoundary.IsSet()) return false;

    constexpr double BoundaryInsetCm = 38.;
    constexpr double ClearWalkCm = 46.;
    const FVector Reach = GateNormal.GetSafeNormal2D() * ClearWalkCm;
    const FTransform& Boundary = RoomBoundary.GetValue();
    const auto HasClearance = [&Boundary, this](const FVector& Point)
    {
        const FVector Local = Boundary.InverseTransformPositionNoScale(Point);
        return FMath::Abs(Local.X) + BoundaryInsetCm <= RoomBoundarySize.X * .5
            && FMath::Abs(Local.Y) + BoundaryInsetCm <= RoomBoundarySize.Y * .5;
    };
    return HasClearance(Eye) && HasClearance(Gate + Reach) && HasClearance(Gate - Reach)
        && !RoomObstacles.BlocksWalkingPath(Gate + Reach, Gate - Reach);
}

void AJXXRCharacter::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    bPoseValid = UpdateTrackedPose(DeltaSeconds);
    if (AJXRhythmStage::IsRhythmWorld(GetWorld()))
    {
        AJXRhythmStage* Rhythm = AJXRhythmStage::Find(GetWorld());
        if (!Rhythm)
        {
            SetPrompt(TEXT("MUSIC STAGE UNAVAILABLE"));
            return;
        }
        UpdatePassthrough(!Rhythm->IsInRhythmDestination());
        Instructions->SetVisibility(false);
        const uint32 Revision = JXOpenXR::GetRoomOriginRevision();
        if (RoomOriginRevision != Revision)
        {
            RoomOriginRevision = Revision;
            ++SceneTrackingRevision;
            Rhythm->LoseTracking();
            for (FHandState& Hand : Hands) Hand.bTracked = false;
        }
        UpdateScannedRoom(bPoseValid && Streaming && Streaming->IsReady() &&
            Rhythm->GetSelectedIndex() == INDEX_NONE, false);
        if (bPoseValid)
        {
            RefreshRoomBoundary();
            Rhythm->UpdateXRPose(HeadLocation, HeadForward, DeltaSeconds);
            UpdateHands(DeltaSeconds);
        }
        else
        {
            Rhythm->LoseTracking();
            for (FHandState& Hand : Hands) Hand.bTracked = false;
        }
        return;
    }
    const bool bInHub = IsInHub(Streaming);
    const uint32 NewOriginRevision = JXOpenXR::GetRoomOriginRevision();
    if (RoomOriginRevision != NewOriginRevision)
    {
        RoomOriginRevision = NewOriginRevision;
        ++SceneTrackingRevision;
        bRoomLayoutDirty = true;
        if (FirstObstacleCorner.IsSet() || RoomObstacles.Num() > 0 || RoomObstacles.NumScanned() > 0)
        {
            const bool bHadManual = FirstObstacleCorner.IsSet() || RoomObstacles.Num() > 0;
            FirstObstacleCorner.Reset();
            RoomObstacles.Clear();
            ObstaclePreviewUntil = 0.;
            if (bHadManual) SetObstacleFeedback(TEXT("ROOM ORIGIN CHANGED - MARK OBSTACLES AGAIN"));
            UE_LOG(LogTemp, Display, TEXT("JX obstacles: discarded calibration after tracking space change"));
        }
    }
    const bool bReady = IsValid(Streaming) && Streaming->IsReady();
    if (bReady && bPoseValid && bInHub) RefreshRoomBoundary();
    UpdateScannedRoom(bReady && bInHub);
    if (bInHub && bRoomLayoutDirty)
    {
        DoorPlacements.Reset();
        PortalApproaches.Reset();
        bHavePreviousHead = false;
        bPortalClearRequired = false;
        bRoomLayoutDirty = false;
    }
    if (bReady && bPoseValid) UpdateRoomscalePortals();
    UpdatePassthrough(bInHub);
    ObstacleMarkPoint->SetHiddenInGame(!bInHub || !bPoseValid || !FirstObstacleCorner.IsSet());
    RoomObstacles.SetVisible(bPoseValid && !bInHub && bReady,
        bPoseValid && bInHub && GetWorld()->GetTimeSeconds() < ObstaclePreviewUntil);
    if (!bPoseValid)
    {
        ReleaseGrab(0, false);
        ReleaseGrab(1, false);
        if (HasActiveCore()) StabilizeReleased();
        TrackedBody->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        bHavePreviousHead = false;
        PortalApproaches.Reset();
        RetryGestureSeconds = 0.f;
        for (FHandState& Hand : Hands) Hand.bTracked = false;
        SetPrompt(bInHub && GetWorld()->GetTimeSeconds() < ObstacleFeedbackUntil ?
            ObstacleFeedback : FString(TEXT("WAITING FOR HEAD TRACKING")));
        return;
    }
    UpdateHands(DeltaSeconds);

    if (!IsValid(Streaming) || !Streaming->IsReady())
    {
        SetPrompt(IsValid(Streaming) && Streaming->State == EJXSeamlessWorldState::Failed ?
            TEXT("WORLD LOAD FAILED - RESTART GAME") : TEXT("LOADING WORLDS"));
        return;
    }
    if (!bTestMode && !FirstObstacleCorner.IsSet()) UpdatePortalCrossing();
    if (!Streaming->IsReady()) return;
    if (IsCombatPaused())
    {
        if (RecoveryState == EJXRecoveryState::AwaitingRetry && Hands[0].bPinching && Hands[1].bPinching)
        {
            RetryGestureSeconds += DeltaSeconds;
            if (RetryGestureSeconds >= .55f) ConfirmAction();
        }
        else RetryGestureSeconds = 0.f;
        SetPrompt(RecoveryState == EJXRecoveryState::AwaitingRetry ?
            TEXT("A OR PINCH BOTH HANDS TO RETRY") : TEXT("RECOVERING - STAY IN PLACE"));
        return;
    }

    if (!IsValid(HeldTrackedBall) && (Hands[0].CatchRemaining > 0.f || Hands[1].CatchRemaining > 0.f))
        for (TActorIterator<ABWEnergyBall> It(GetWorld()); It; ++It)
            if (TryCatchBall(*It)) break;
    for (FHandState& Hand : Hands) Hand.CatchRemaining = FMath::Max(0.f, Hand.CatchRemaining - DeltaSeconds);

    if (!bInHub && Hands[0].bTracked && Hands[1].bTracked && !IsValid(HeldTrackedBall))
        UpdateStabilize(DeltaSeconds);
    else if (HasActiveCore())
        StabilizeReleased();

    if (bTestMode)
    {
        SetPrompt(JXOpenXR::HasPassthrough() ?
            TEXT("MR CHECK: PINCH / RELEASE") : TEXT("VR CHECK: PINCH / RELEASE"));
        return;
    }
    if (bInHub)
    {
        if (GetWorld()->GetTimeSeconds() < ObstacleFeedbackUntil) SetPrompt(ObstacleFeedback);
        else if (FirstObstacleCorner.IsSet()) SetPrompt(TEXT("POINT 1 SET\nA / RIGHT PINCH: POINT 2   |   GRIP: CANCEL"));
        else if (bNeedsRoomscaleBoundary) SetPrompt(TEXT("SET A ROOM-SCALE BOUNDARY"));
        else if (bPlayAreaTooSmall) SetPrompt(TEXT("MOVE TO THE CENTER OF YOUR PLAY AREA"));
        else if (!ScannedRoomStatus.IsEmpty()) SetPrompt(ScannedRoomStatus);
        else if (RoomObstacles.NumScanned() > 0)
            SetPrompt(FString::Printf(TEXT("WALK THROUGH A PORTAL\nROOM SCAN: %d OBSTACLES"), RoomObstacles.NumScanned()));
        else if (RightController->IsTracked() || Hands[1].bBareHand)
            SetPrompt(FString::Printf(TEXT("WALK THROUGH A PORTAL\nA / RIGHT PINCH: MARK OBSTACLE (%d)"), RoomObstacles.Num()));
        else SetPrompt(TEXT("WALK THROUGH A PORTAL"));
    }
    else if (RoomObstacles.IsNear(HeadLocation))
    {
        SetPrompt(TEXT("KEEP CLEAR - MARKED REAL OBSTACLE"));
    }
    else
    {
        SetPrompt(Hands[0].bBareHand || Hands[1].bBareHand ? TEXT("PINCH TO CATCH   |   BOTH HANDS STABILIZE") :
            TEXT("SHOW HANDS TO THE HEADSET   |   WALK BACK TO RETURN"));
    }
}

void AJXXRCharacter::UpdatePassthrough(bool bInHub)
{
    ULevel* ActiveLevel = IsValid(Streaming) && Streaming->IsReady() ? Streaming->GetActiveVisibleLevel() : nullptr;
    ULevel* HubLevel = bInHub && JXOpenXR::HasPassthrough() ? ActiveLevel : nullptr;
    MRScene.Update(HubLevel);
    const bool bShow = IsValid(HubLevel);
    AJXPortal* ReturnPortal = nullptr;
#if PLATFORM_ANDROID
    if (!bInHub && IsValid(ActiveLevel) && bPoseValid && !DoorPlacements.IsEmpty())
    {
        for (AActor* Actor : ActiveLevel->Actors)
        {
            AJXPortal* Portal = Cast<AJXPortal>(Actor);
            if (IsValid(Portal) && !Portal->IsHidden() && Portal->DoorVisual &&
                Portal->DestinationMap == Streaming->WorldMaps[0])
            {
                ReturnPortal = Portal;
                break;
            }
        }
    }
#endif
    JXOpenXR::ShowPassthrough(bShow, ReturnPortal);
    if (bShowingHubCamera != bShow)
    {
        bShowingHubCamera = bShow;
        UE_LOG(LogTemp, Display, TEXT("JX MR: game camera underlay=%d"), bShow);
    }
}

void AJXXRCharacter::SetObstacleFeedback(const TCHAR* Message)
{
    ObstacleFeedback = Message;
    ObstacleFeedbackUntil = GetWorld()->GetTimeSeconds() + 4.;
    if (IsInHub(Streaming)) SetPrompt(ObstacleFeedback);
    UE_LOG(LogTemp, Display, TEXT("JX obstacles: %s"), Message);
}

void AJXXRCharacter::MarkObstacle(const FVector& Sample)
{
    if (!bShowingHubCamera)
    {
        SetObstacleFeedback(TEXT("WAIT FOR REALITY PASSTHROUGH"));
        return;
    }
    IXRTrackingSystem* XR = GEngine ? GEngine->XRSystem.Get() : nullptr;
    FTransform Stage;
    FVector2D RoomSize;
    if (!XR || !XR->GetPlayAreaRect(Stage, RoomSize) || RoomSize.X <= 0. || RoomSize.Y <= 0.)
    {
        SetObstacleFeedback(TEXT("SET A ROOM-SCALE BOUNDARY BEFORE MARKING"));
        return;
    }

    Stage = Stage.GetRelativeTransform(XR->GetTrackingToWorldTransform()) * TrackingOrigin->GetComponentTransform();
    if (!FirstObstacleCorner.IsSet())
    {
        FirstObstacleCorner = Sample;
        ObstaclePreviewUntil = 0.;
        ObstacleMarkPoint->SetWorldLocation(Sample);
        ObstacleMarkPoint->SetHiddenInGame(false);
        PortalApproaches.Reset();
        bHavePreviousHead = false;
        SetObstacleFeedback(TEXT("POINT 1 SET\nMOVE AT LEAST 20 CM SIDEWAYS, THEN MARK POINT 2"));
        return;
    }
    if (!RoomObstacles.AddBox(*this, Stage, FirstObstacleCorner.GetValue(), Sample, Stage.GetLocation()))
    {
        SetObstacleFeedback(TEXT("POINTS TOO CLOSE OR OUT OF RANGE - TRY AGAIN"));
        return;
    }
    FirstObstacleCorner.Reset();
    ObstacleMarkPoint->SetHiddenInGame(true);
    ObstaclePreviewUntil = GetWorld()->GetTimeSeconds() + 2.;
    DoorPlacements.Reset();
    bHavePreviousHead = false;
    SetObstacleFeedback(TEXT("OBSTACLE MARKED   |   LEFT GRIP: UNDO"));
    UE_LOG(LogTemp, Display, TEXT("JX obstacles: manual marks=%d"), RoomObstacles.Num());
}

void AJXXRCharacter::SetPrompt(const FString& Prompt)
{
    if (Prompt == LastPrompt) return;
    LastPrompt = Prompt;
    Instructions->SetText(FText::FromString(Prompt));
}

void AJXXRCharacter::RefreshRoomBoundary()
{
    const double Now = GetWorld()->GetTimeSeconds();
    if (Now < NextBoundaryCheck) return;
    NextBoundaryCheck = Now + .5;
    IXRTrackingSystem* XR = GEngine ? GEngine->XRSystem.Get() : nullptr;
    FVector2D Size = FVector2D::ZeroVector;
    FTransform Stage;
    const bool bHasBoundary = XR && XR->GetPlayAreaRect(Stage, Size) && Size.X > 0. && Size.Y > 0.;
    bNeedsRoomscaleBoundary = PLATFORM_ANDROID && !bHasBoundary;
    if (!bHasBoundary)
    {
        if (AJXRhythmStage::IsRhythmWorld(GetWorld())) RoomBoundary.Reset();
        return;
    }
    if (XR->GetSystemName() == FName(TEXT("OpenXR"))) Swap(Size.X, Size.Y);
    Stage = Stage.GetRelativeTransform(XR->GetTrackingToWorldTransform()) * TrackingOrigin->GetComponentTransform();
    if (RoomBoundary.IsSet())
    {
        const FTransform& Previous = RoomBoundary.GetValue();
        const bool bSameRoom = Size.Equals(RoomBoundarySize, 5.) &&
            Stage.GetLocation().Equals(Previous.GetLocation(), 10.) &&
            Stage.GetRotation().AngularDistance(Previous.GetRotation()) < FMath::DegreesToRadians(4.);
        if (bSameRoom) return;
        FirstObstacleCorner.Reset();
        RoomObstacles.Clear();
        ++SceneTrackingRevision;
        ObstaclePreviewUntil = 0.;
        DoorPlacements.Reset();
        PortalApproaches.Reset();
        bHavePreviousHead = false;
        bPortalClearRequired = false;
        SetObstacleFeedback(TEXT("ROOM BOUNDARY UPDATED"));
        UE_LOG(LogTemp, Display, TEXT("JX obstacles: discarded previous room marks after room boundary updated"));
    }
    RoomBoundary = Stage;
    RoomBoundarySize = Size;
}

void AJXXRCharacter::UpdateScannedRoom(bool bHubReady, bool bAllowRoomPrompts)
{
#if WITH_JX_PICO_ROOM_SCENE
    UGameInstance* Instance = GetGameInstance();
    UJXPicoSceneSource* Source = Instance ? Instance->GetSubsystem<UJXPicoSceneSource>() : nullptr;
    if (!Source) return;
    Source->Update(bHubReady, bPoseValid, SceneTrackingRevision, bAllowRoomPrompts);
    ScannedRoomStatus = Source->GetStatusText();
    const uint64 Revision = Source->GetSnapshotRevision();
    if (Revision == AppliedSceneRevision) return;

    const TArray<FJXPicoRoomSample>& Samples = Source->GetSamples();
    if (!Samples.IsEmpty() && (!bPoseValid || !bHubReady)) return;
    IXRTrackingSystem* XR = GEngine ? GEngine->XRSystem.Get() : nullptr;
    if (!XR) return;
    const double WorldToMeters = XR->GetWorldToMetersScale();
    TArray<FJXScannedBox> Boxes;
    Boxes.Reserve(Samples.Num());
    for (const FJXPicoRoomSample& Sample : Samples)
    {
        const FJXRoomMeasurement Measurement{
            Sample.CenterMeters, Sample.Rotation, Sample.SizeMeters,
            Sample.bWall ? EJXRoomObstacleKind::Wall : EJXRoomObstacleKind::Furniture
        };
        FJXScannedBox Box;
        if (JXRoomGeometry::MakeBox(Measurement, WorldToMeters, Box)) Boxes.Add(Box);
    }
    const bool bUsedScannedRoom = RoomObstacles.NumScanned() > 0;
    if (RoomObstacles.ReplaceScanned(*this, TrackingOrigin->GetComponentTransform(), Boxes))
    {
        AppliedSceneRevision = Revision;
        bRoomLayoutDirty |= bUsedScannedRoom || !Boxes.IsEmpty();
    }
#endif
}

void AJXXRCharacter::UpdateRoomscalePortals()
{
    const bool bHub = IsInHub(Streaming);
    const auto ActiveMap = Streaming->GetActiveMap();
    if (bHub && DoorPlacements.IsEmpty())
    {
        if (bNeedsRoomscaleBoundary) return;
        const FVector CenterAnchor = RoomBoundary ? RoomBoundary->GetLocation() : RoomCenter;
        const FVector PlacementCenter = bPlayAreaTooSmall ?
            FVector(HeadLocation.X, HeadLocation.Y, RoomCenter.Z) : FVector(CenterAnchor.X, CenterAnchor.Y, RoomCenter.Z);
        const FVector Start = RoomBoundary ? RoomBoundary->InverseTransformPosition(PlacementCenter) : FVector::ZeroVector;
        const FVector2D SafeHalfSize = RoomBoundarySize * .5 - FVector2D(44.);

        TMap<TSoftObjectPtr<UWorld>, FTransform> CandidatePlacements;
        for (TActorIterator<AJXPortal> It(GetWorld()); It; ++It)
        {
            if (!IsVisibleLevelActor(*It) || It->IsHidden() || It->DestinationMap.IsNull()) continue;
            const FTransform& Authored = AuthoredDoors.FindOrAdd(It->DestinationMap, It->GetActorTransform());
            const FVector Preferred = (Authored.GetLocation() - RoomCenter).GetSafeNormal2D();
            if (Preferred.IsNearlyZero()) continue;
            constexpr double Angles[] = {0., 20., -20., 40., -40., 60., -60., 80., -80.};
            bool bPlaced = false;
            for (const double Angle : Angles)
            {
                const FVector Direction = Preferred.RotateAngleAxis(Angle, FVector::UpVector);
                double Distance = 117.;
                if (RoomBoundary)
                {
                    if (SafeHalfSize.X <= FMath::Abs(Start.X) || SafeHalfSize.Y <= FMath::Abs(Start.Y)) break;
                    const FVector Ray = RoomBoundary->InverseTransformVectorNoScale(Direction);
                    if (!FMath::IsNearlyZero(Ray.X)) Distance = FMath::Min(Distance, (FMath::Sign(Ray.X)*SafeHalfSize.X - Start.X) / Ray.X);
                    if (!FMath::IsNearlyZero(Ray.Y)) Distance = FMath::Min(Distance, (FMath::Sign(Ray.Y)*SafeHalfSize.Y - Start.Y) / Ray.Y);
                }
                if (Distance < 46. || RoomObstacles.BlocksWalkingPath(PlacementCenter, PlacementCenter + Direction * (Distance + 36.))) continue;
                FVector Center = PlacementCenter + Direction * Distance;
                Center.Z = Authored.GetLocation().Z;
                bool bOverlapsDoor = false;
                for (const auto& Entry : CandidatePlacements)
                {
                    if (FVector::DistSquared2D(Center, Entry.Value.GetLocation()) < FMath::Square(75.))
                    {
                        bOverlapsDoor = true;
                        break;
                    }
                }
                if (bOverlapsDoor) continue;
                FVector Scale = Authored.GetScale3D();
                Scale.Y *= FMath::Clamp(Distance / 130., .45, .9);
                CandidatePlacements.Add(It->DestinationMap, FTransform((-Direction).Rotation(), Center, Scale));
                bPlaced = true;
                break;
            }
            if (!bPlaced)
            {
                if (!bPlayAreaTooSmall) UE_LOG(LogTemp, Warning, TEXT("JX XR: waiting for a stance with enough boundary clearance"));
                bPlayAreaTooSmall = true;
                return;
            }
        }
        if (CandidatePlacements.Num() != Streaming->WorldMaps.Num() - 1) return;
        DoorPlacements = MoveTemp(CandidatePlacements);
        bPlayAreaTooSmall = false;
    }

    for (TActorIterator<AJXPortal> It(GetWorld()); It; ++It)
    {
        if (!IsVisibleLevelActor(*It) || It->IsHidden() || It->DestinationMap.IsNull()) continue;
        if (const FTransform* Placement = DoorPlacements.Find(bHub ? It->DestinationMap : ActiveMap);
            Placement && !It->GetActorTransform().Equals(*Placement))
        {
            It->SetActorTransform(*Placement, false, nullptr, ETeleportType::TeleportPhysics);
            UE_LOG(LogTemp, Display, TEXT("JX XR: placed %s"), *It->PortalLabel.ToString());
        }
    }
}

void AJXXRCharacter::UpdatePortalCrossing()
{
    if (DoorPlacements.IsEmpty() || bPlayAreaTooSmall || bNeedsRoomscaleBoundary) return;
    if (!bHavePreviousHead || FVector::DistSquared(PreviousHeadLocation, HeadLocation) > FMath::Square(55.))
    {
        PreviousHeadLocation = HeadLocation;
        bHavePreviousHead = true;
        PortalApproaches.Reset();
        return;
    }
    PreviousHeadLocation = HeadLocation;
    if (bPortalClearRequired)
    {
        // A paired doorway shares the very same plane. Walk clear before crossing it back.
        bPortalClearRequired = FMath::Abs(CrossedDoor.InverseTransformPositionNoScale(HeadLocation).X) < 34.;
        if (bPortalClearRequired) return;
    }
    for (TActorIterator<AJXPortal> It(GetWorld()); It; ++It)
    {
        AJXPortal* Portal = *It;
        if (!IsVisibleLevelActor(Portal) || Portal->IsHidden() || !Portal->Trigger || Portal->DestinationMap.IsNull()) continue;
        const FTransform Plane = Portal->Trigger->GetComponentTransform();
        const FVector Local = Plane.InverseTransformPositionNoScale(HeadLocation);
        const FVector Extent = Portal->Trigger->GetScaledBoxExtent();
        const TWeakObjectPtr<AJXPortal> Key(Portal);
        if (FMath::Abs(Local.X) > 86. || FMath::Abs(Local.Y) > Extent.Y + 12. || FMath::Abs(Local.Z) > Extent.Z + 12.)
        {
            PortalApproaches.Remove(Key);
            continue;
        }
        constexpr double Threshold = 7.;
        if (FMath::Abs(Local.X) < Threshold) continue;
        if (const FVector* Before = PortalApproaches.Find(Key); Before && PassesThroughOpening(*Before, Local, Extent))
        {
            EncounterChest = GetTrackedBodyAim();
            EncounterForward = Plane.GetRotation().GetForwardVector().GetSafeNormal2D() * FMath::Sign(Local.X);
            if (Streaming->RequestSwitch(Cast<APlayerController>(GetController()), Portal->DestinationMap))
            {
                UpdatePassthrough(IsInHub(Streaming));
                CrossedDoor = Plane;
                bPortalClearRequired = true;
                PortalApproaches.Reset();
                UE_LOG(LogTemp, Display, TEXT("JX XR: walked through %s"), *Portal->PortalLabel.ToString());
                return;
            }
        }
        PortalApproaches.Add(Key, Local);
    }
}

void AJXXRCharacter::ConfirmAction()
{
    if (AJXRhythmStage* Rhythm = AJXRhythmStage::Find(GetWorld()))
    {
        if (bPoseValid) Rhythm->Confirm();
        return;
    }
    if (AJXRhythmStage::IsRhythmWorld(GetWorld())) return;
    if (IsInHub(Streaming))
    {
#if WITH_JX_PICO_ROOM_SCENE
        if (bPoseValid && Streaming->IsReady())
        {
            if (UGameInstance* Instance = GetGameInstance())
            {
                if (UJXPicoSceneSource* Source = Instance->GetSubsystem<UJXPicoSceneSource>(); Source && Source->RequestScan())
                    return;
            }
        }
#endif
        UE_LOG(LogTemp, Display, TEXT("JX obstacles: A pressed (ready=%d head=%d controller=%d)"),
            Streaming->IsReady(), bPoseValid, RightController->IsTracked());
        if (!bPoseValid || !RightController->IsTracked())
        {
            SetObstacleFeedback(TEXT("KEEP RIGHT CONTROLLER IN VIEW AND PRESS A AGAIN"));
            return;
        }
        MarkObstacle(RightController->GetComponentLocation());
        return;
    }
    if (!bPoseValid || !IsValid(Streaming) || !Streaming->IsReady() || RecoveryState != EJXRecoveryState::AwaitingRetry) return;
    RetryGestureSeconds = 0.f;
    ResumeEncounter();
    UE_LOG(LogTemp, Display, TEXT("JX XR: player confirmed in-place retry"));
}

void AJXXRCharacter::ControllerGrab(int32 Index)
{
    if (AJXRhythmStage* Rhythm = AJXRhythmStage::Find(GetWorld()))
    {
        if (bPoseValid && !Hands[Index].bBareHand)
        {
            if (Index == 0) Rhythm->ReturnToSelection();
            else Rhythm->DesktopStrike();
        }
        return;
    }
    if (AJXRhythmStage::IsRhythmWorld(GetWorld())) return;
    if (bPoseValid && IsInHub(Streaming))
    {
        if (FirstObstacleCorner.IsSet())
        {
            FirstObstacleCorner.Reset();
            SetObstacleFeedback(TEXT("MARKING CANCELLED"));
        }
        else if (Index == 0 && RoomObstacles.RemoveLast())
        {
            ObstaclePreviewUntil = 0.;
            DoorPlacements.Reset();
            bHavePreviousHead = false;
            SetObstacleFeedback(TEXT("LAST OBSTACLE REMOVED"));
            UE_LOG(LogTemp, Display, TEXT("JX obstacles: manual marks=%d"), RoomObstacles.Num());
        }
        return;
    }
    if (!Hands[Index].bBareHand) PressGrab(Index);
}

void AJXXRCharacter::ControllerRelease(int32 Index, bool bThrow)
{
    if (!Hands[Index].bBareHand) ReleaseGrab(Index, bThrow);
}

void AJXXRCharacter::OnLevelSwitched(FName Destination, bool bSucceeded)
{
    if (!bSucceeded) return;
    if (IsInHub(Streaming))
    {
        RetryGestureSeconds = 0.f;
        LeaveEncounterRecovery();
        return;
    }
    const FVector Right = FVector::CrossProduct(FVector::UpVector, EncounterForward);
    const FRotator FacePlayer = (-EncounterForward).Rotation();
    for (TActorIterator<AJXStabilityCore> It(GetWorld()); It; ++It)
    {
        if (!IsVisibleLevelActor(*It) || !IsValid(It->TargetNode)) continue;
        // Two objectives are reachable from the player's stance on entry.
        It->PlaceForTrackedPlay(EncounterChest + EncounterForward * 54.f - Right * 18.f, FacePlayer);
        It->TargetNode->SetActorLocationAndRotation(EncounterChest + EncounterForward * 48.f + Right * 38.f, FacePlayer);
        It->TargetNode->InjectionRadius = 24.f;
        if (ABWBallEmitter* Enemy = It->RequiredEnemy)
        {
            Enemy->SetActorLocationAndRotation(EncounterChest + EncounterForward * 680.f + FVector(0.f, 0.f, 35.f), FacePlayer);
            UE_LOG(LogTemp, Display, TEXT("JX guardian %s: stationed (enabled=%d, autofire=%d, interval=%.1fs, projectile=%s)"),
                *GetNameSafe(Enemy), Enemy->bEmitterEnabled, Enemy->bAutoFire, Enemy->FireInterval, *GetNameSafe(Enemy->BallClass.Get()));
        }
    }
    UE_LOG(LogTemp, Display, TEXT("JX XR: stationed encounter for %s"), *Destination.ToString());
}

void AJXXRCharacter::PressGrab(int32 Index)
{
    if (!bPoseValid || !Hands[Index].bTracked || IsCombatPaused() ||
        !IsValid(Streaming) || !Streaming->IsReady() || IsValid(HeldTrackedBall) || HasActiveCore()) return;
    Hands[Index].bPressed = true;
    Hands[Index].CatchRemaining = CatchBufferSeconds;
    if (bTestMode)
    {
        FActorSpawnParameters Params;
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        ABWEnergyBall* Ball = GetWorld()->SpawnActor<ABWEnergyBall>(Hands[Index].Position, FRotator::ZeroRotator, Params);
        if (Ball)
        {
            Ball->bUnlimitedThrowRange = false;
            Ball->LaunchTowards(Hands[Index].Position);
            if (!TryCatchBall(Ball)) Ball->Destroy();
        }
    }
}

bool AJXXRCharacter::TryCatchBall(ABWEnergyBall* Ball)
{
    if (AJXRhythmStage::IsRhythmWorld(GetWorld())) return false;
    if (!bPoseValid || !IsValid(Ball) || IsCombatPaused() || IsValid(HeldTrackedBall) || HasActiveCore()) return false;
    for (int32 Index = 0; Index < 2; ++Index)
    {
        FHandState& State = Hands[Index];
        if (!State.bTracked || !State.bPressed || State.CatchRemaining <= 0.f || !Ball->TryGrab(GetHandAnchor(Index))) continue;
        HeldTrackedBall = Ball;
        HoldingHand = Index;
        UE_LOG(LogTemp, Display, TEXT("JX XR: caught with %s %s"), Index == 0 ? TEXT("left") : TEXT("right"),
            State.bBareHand ? TEXT("pinch") : TEXT("controller"));
        return true;
    }
    return false;
}

void AJXXRCharacter::ReleaseGrab(int32 Index, bool bThrow)
{
    FHandState& State = Hands[Index];
    State.bPressed = false;
    State.CatchRemaining = 0.f;
    if (HoldingHand != Index) return;
    if (IsValid(HeldTrackedBall))
    {
        if (bThrow && bPoseValid && State.bTracked && !IsCombatPaused())
        {
            const float Speed = State.Velocity.Size();
            const FVector Direction = Speed >= 90.f ? State.Velocity.GetSafeNormal() :
                AssistedThrowDirection(HeadForward, HeadLocation, State.Position, HeldTrackedBall);
            HeldTrackedBall->Throw(Direction, FMath::Clamp(Speed * 1.15f, 350.f, 1100.f));
            UE_LOG(LogTemp, Display, TEXT("JX XR: released tracked throw (hand speed %.0f cm/s)"), Speed);
        }
        else HeldTrackedBall->ReleaseWithoutThrow();
    }
    HeldTrackedBall = nullptr;
    HoldingHand = INDEX_NONE;
}

void AJXXRCharacter::PrepareForStreamedWorldSwitch()
{
    ReleaseGrab(0, false);
    ReleaseGrab(1, false);
    Super::PrepareForStreamedWorldSwitch();
    // Returned projectiles can be unlimited. Clear them before hiding the outgoing level.
    for (TActorIterator<ABWEnergyBall> It(GetWorld()); It; ++It) It->Destroy();
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXPortalWalkTest, "Project.JieXi.XR.WalkThroughAperture",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FJXPortalWalkTest::RunTest(const FString&)
{
    const FVector Extent(35., 75., 115.);
    TestTrue(TEXT("Walk through the middle"), PassesThroughOpening({15., 5., 35.}, {-9., 5., 35.}, Extent));
    TestTrue(TEXT("Walk back through the paired doorway"), PassesThroughOpening({-15., 5., 35.}, {9., 5., 35.}, Extent));
    TestFalse(TEXT("Turn while remaining on one side"), PassesThroughOpening({15., 5., 35.}, {9., -20., 30.}, Extent));
    TestFalse(TEXT("Wobble around the doorway plane"), PassesThroughOpening({3., 5., 35.}, {-6., 5., 35.}, Extent));
    TestFalse(TEXT("Walk past the oval opening"), PassesThroughOpening({15., 65., 85.}, {-9., 65., 85.}, Extent));
    return true;
}
#endif
