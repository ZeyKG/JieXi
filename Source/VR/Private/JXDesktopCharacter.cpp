#include "JXDesktopCharacter.h"
#include "BWEnergyBall.h"
#include "BWBallEmitter.h"
#include "JXHealthComponent.h"
#include "JXHealthBarComponent.h"
#include "JXEncounterLibrary.h"
#include "JXStabilityCore.h"
#include "JXSeamlessWorld.h"
#include "JXRhythmStage.h"
#include "JXPrototypeWorld.h"
#include "JXRealityWorldManager.h"
#include "JXAlignedWorld.h"
#include "JXPortal.h"
#include "Components/BoxComponent.h"
#include "JXTravelSubsystem.h"
#include "Engine/GameInstance.h"
#include "Camera/CameraComponent.h"
#include "Components/InputComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "EngineUtils.h"
#include "Engine/Level.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "UObject/ConstructorHelpers.h"
#include "TimerManager.h"

namespace
{
    FVector ReadDesktopMovement(const APlayerController& Controller)
    {
        const FRotator Heading(0.f, Controller.GetControlRotation().Yaw, 0.f);
        const float Forward = (Controller.IsInputKeyDown(EKeys::W) ? 1.f : 0.f) -
            (Controller.IsInputKeyDown(EKeys::S) ? 1.f : 0.f);
        const float Right = (Controller.IsInputKeyDown(EKeys::D) ? 1.f : 0.f) -
            (Controller.IsInputKeyDown(EKeys::A) ? 1.f : 0.f);
        return Heading.RotateVector(FVector(Forward, Right, 0.f)).GetClampedToMaxSize(1.);
    }
}

AJXDesktopCharacter::AJXDesktopCharacter()
{
    PrimaryActorTick.bCanEverTick = true;
    HubMap = TSoftObjectPtr<UWorld>(FSoftObjectPath(TEXT("/Game/BetweenWorlds/Maps/L_JX_OutdoorReality.L_JX_OutdoorReality")));
    bUseControllerRotationYaw = true;
    GetCharacterMovement()->bOrientRotationToMovement = false;
    GetCharacterMovement()->MaxWalkSpeed = 450.f;
    Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("DesktopCamera"));
    Camera->SetupAttachment(GetRootComponent());
    Camera->SetRelativeLocation(FVector(0.f, 0.f, 64.f));
    Camera->bUsePawnControlRotation = true;
    SimulatedHand = CreateDefaultSubobject<USceneComponent>(TEXT("SimulatedHand"));
    SimulatedHand->SetupAttachment(Camera);
    SimulatedHand->SetRelativeLocation(FVector(100.f, 20.f, -20.f));
    SimulatedHand->ComponentTags.Add(TEXT("BWHand"));
    HandMarker = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("HandMarker"));
    HandMarker->SetupAttachment(SimulatedHand);
    HandMarker->SetRelativeScale3D(FVector(.12f));
    HandMarker->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    if (Sphere.Succeeded()) HandMarker->SetStaticMesh(Sphere.Object);
    SimulatedLeftHand = CreateDefaultSubobject<USceneComponent>(TEXT("SimulatedLeftHand"));
    SimulatedLeftHand->SetupAttachment(Camera);
    SimulatedLeftHand->SetRelativeLocation(FVector(100.f, -20.f, -20.f));
    LeftHandMarker = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("LeftHandMarker"));
    LeftHandMarker->SetupAttachment(SimulatedLeftHand);
    LeftHandMarker->SetRelativeScale3D(FVector(.12f));
    LeftHandMarker->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    LeftHandMarker->SetVisibility(false);
    if (Sphere.Succeeded()) LeftHandMarker->SetStaticMesh(Sphere.Object);
    Shield = CreateDefaultSubobject<UJXHealthComponent>(TEXT("Shield"));
    ShieldDisplay = CreateDefaultSubobject<UJXHealthBarComponent>(TEXT("ShieldDisplay"));
    ShieldDisplay->SetupAttachment(Camera);
    ShieldDisplay->SetRelativeLocation(FVector(95.f,-35.f,-28.f));
    ShieldDisplay->SetRelativeRotation(FRotator(0.f,180.f,0.f));
    ShieldDisplay->SetRelativeScale3D(FVector(.075f));
    ShieldDisplay->bFaceLocalCamera = false;
    ShieldDisplay->DisplayLabel = FText::FromString(TEXT("SHIELD"));
}

void AJXDesktopCharacter::BeginPlay()
{
    Super::BeginPlay();
    if (HealthBarWidgetClass) { ShieldDisplay->SetWidgetClass(HealthBarWidgetClass); ShieldDisplay->InitWidget(); }
    Shield->OnDepleted.AddUniqueDynamic(this,&AJXDesktopCharacter::HandleShieldDepleted);
    Shield->OnHealthChanged.AddUniqueDynamic(this,&AJXDesktopCharacter::HandleShieldChanged);
    HandleShieldChanged(Shield->CurrentHealth,Shield->MaxHealth);
}
void AJXDesktopCharacter::EndPlay(const EEndPlayReason::Type Reason)
{
    GetWorldTimerManager().ClearTimer(RecoveryTimer);
    Shield->OnDepleted.RemoveAll(this);
    Shield->OnHealthChanged.RemoveAll(this);
    Super::EndPlay(Reason);
}
float AJXDesktopCharacter::TakeDamage(float Amount, const FDamageEvent& Event, AController* InstigatorController, AActor* Causer)
{
    if (IsCombatPaused()) return 0.f;
    const float Applied = Shield->ReceiveDamage(Amount);
    if (Applied > 0.f) Super::TakeDamage(Applied,Event,InstigatorController,Causer);
    return Applied;
}
void AJXDesktopCharacter::HandleShieldChanged(float Current, float Maximum) { ShieldDisplay->UpdateHealth(Current,Maximum); }
void AJXDesktopCharacter::HandleShieldDepleted()
{
    if (IsCombatPaused()) return;
    RecoveryState = EJXRecoveryState::Recovering;
    Shield->bInvulnerable = true;
    PrepareForStreamedWorldSwitch();
    UJXEncounterLibrary::ResetCurrentEncounter(this);
    ShieldDisplay->SetHint(FText::FromString(TEXT("RECOVERING - STAY COMFORTABLE")));
    OnRecoveryChanged.Broadcast(RecoveryState);
    OnRecoveryVisualRequested(true);
    GetWorldTimerManager().SetTimer(RecoveryTimer,this,&AJXDesktopCharacter::FinishRecovery,FMath::Max(.1f,RecoverySeconds),false);
}
void AJXDesktopCharacter::FinishRecovery()
{
    Shield->Restore();
    RecoveryState = EJXRecoveryState::AwaitingRetry;
    ShieldDisplay->SetHint(FText::FromString(UsesTrackedXR() ? TEXT("A OR PINCH BOTH HANDS TO RETRY") : TEXT("READY? PRESS E TO CONTINUE")));
    OnRecoveryChanged.Broadcast(RecoveryState);
}
void AJXDesktopCharacter::ResumeEncounter()
{
    if (RecoveryState != EJXRecoveryState::AwaitingRetry) return;
    ActivateEncounter();
}

void AJXDesktopCharacter::LeaveEncounterRecovery()
{
    if (!IsCombatPaused()) return;
    GetWorldTimerManager().ClearTimer(RecoveryTimer);
    if (RecoveryState == EJXRecoveryState::Recovering) Shield->Restore();
    ActivateEncounter();
    UE_LOG(LogTemp, Display, TEXT("JX encounter: recovery cleared after returning to reality"));
}

void AJXDesktopCharacter::ActivateEncounter()
{
    Shield->ProtectFor(RetryProtectionSeconds);
    Shield->bInvulnerable = false;
    RecoveryState = EJXRecoveryState::Active;
    ShieldDisplay->SetHint(FText::GetEmpty());
    OnRecoveryVisualRequested(false);
    OnRecoveryChanged.Broadcast(RecoveryState);
}

void AJXDesktopCharacter::SetupPlayerInputComponent(UInputComponent* Input)
{
    Super::SetupPlayerInputComponent(Input);
    if (AJXRhythmStage::IsRhythmWorld(GetWorld()))
    {
        Input->BindKey(EKeys::LeftMouseButton, IE_Pressed, this, &AJXDesktopCharacter::RhythmStrike);
        Input->BindKey(EKeys::SpaceBar, IE_Pressed, this, &AJXDesktopCharacter::RhythmStrike);
        Input->BindKey(EKeys::E, IE_Pressed, this, &AJXDesktopCharacter::RhythmConfirm);
        Input->BindKey(EKeys::Enter, IE_Pressed, this, &AJXDesktopCharacter::RhythmConfirm);
        Input->BindKey(EKeys::R, IE_Pressed, this, &AJXDesktopCharacter::ReturnToHub);
        Input->BindKey(EKeys::P, IE_Pressed, this, &AJXDesktopCharacter::RhythmPause);
        return;
    }
    Input->BindKey(EKeys::LeftMouseButton, IE_Pressed, this, &AJXDesktopCharacter::GrabPressed);
    Input->BindKey(EKeys::LeftMouseButton, IE_Released, this, &AJXDesktopCharacter::GrabReleased);
    Input->BindKey(EKeys::R, IE_Pressed, this, &AJXDesktopCharacter::ReturnToHub);
    Input->BindKey(EKeys::F, IE_Pressed, this, &AJXDesktopCharacter::StabilizePressed);
    Input->BindKey(EKeys::F, IE_Released, this, &AJXDesktopCharacter::StabilizeReleased);
    Input->BindKey(EKeys::E, IE_Pressed, this, &AJXDesktopCharacter::ResumeEncounter);
}

void AJXDesktopCharacter::CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult)
{
    Super::CalcCamera(DeltaTime, OutResult);
    if (AJXRhythmStage::IsRhythmWorld(GetWorld()))
    {
        // The engine's default near plane can hide a battle aperture before the player reaches it.
        OutResult.PerspectiveNearClipPlane = 1.f;
    }
}

void AJXDesktopCharacter::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (AJXRhythmStage::IsRhythmWorld(GetWorld()))
    {
        if (UsesTrackedXR()) return;

        APlayerController* PC = Cast<APlayerController>(GetController());
        const AJXRhythmStage* Stage = AJXRhythmStage::Find(GetWorld());
        UCharacterMovementComponent* Movement = GetCharacterMovement();
        const bool bCanWalk = PC && Stage && Stage->CanDesktopWalk();
        if (bCanWalk != bRhythmWalking)
        {
            if (bCanWalk)
            {
                Movement->SetMovementMode(MOVE_Walking);
            }
            else
            {
                Movement->StopMovementImmediately();
                ConsumeMovementInputVector();
                Movement->DisableMovement();
            }
            bRhythmWalking = bCanWalk;
        }
        if (bCanWalk)
        {
            const FVector Position = GetActorLocation();
            const double Speed = Movement->Velocity.Size2D();
            if (Speed > UE_KINDA_SMALL_NUMBER)
            {
                const FVector Direction = Stage->ConstrainDesktopWalkInput(Position, Movement->Velocity.GetSafeNormal2D());
                Movement->Velocity.X = Direction.X * Speed;
                Movement->Velocity.Y = Direction.Y * Speed;
            }
            AddMovementInput(Stage->ConstrainDesktopWalkInput(Position, ReadDesktopMovement(*PC)));
        }
        if (PC)
        {
            float X = 0.f, Y = 0.f;
            PC->GetInputMouseDelta(X, Y);
            AddControllerYawInput(X * MouseSensitivity);
            AddControllerPitchInput(-Y * MouseSensitivity);
        }
        return;
    }
    if (bSuppressPortalUntilClear)
    {
        bool bInsidePortal = false;
        bool bStreamingTransition = false;
        for (TActorIterator<AJXSeamlessWorld> It(GetWorld()); It; ++It)
            if (It->IsSwitchInProgress()) { bStreamingTransition = true; break; }
        for (TActorIterator<AJXPortal> It(GetWorld()); It; ++It)
            if (It->Trigger && It->Trigger->IsOverlappingActor(this)) { bInsidePortal = true; break; }
        if (!bInsidePortal && !bStreamingTransition) bSuppressPortalUntilClear = false;
    }
    if (UsesTrackedXR()) return;
    APlayerController* PC = Cast<APlayerController>(GetController());
    if (!PC) return;
    if (bGrabHeld && CatchBufferRemaining > 0.f && !IsValid(HeldBall))
    {
        TryCatch();
        CatchBufferRemaining -= DeltaSeconds;
    }
    if (bStabilizeHeld) UpdateStabilize(DeltaSeconds);
    AddMovementInput(ReadDesktopMovement(*PC));
    float X = 0.f, Y = 0.f;
    PC->GetInputMouseDelta(X, Y);
    AddControllerYawInput(X * MouseSensitivity);
    AddControllerPitchInput(-Y * MouseSensitivity);
}

void AJXDesktopCharacter::GrabPressed()
{
    if (bStabilizeHeld || IsCombatPaused()) return;
    bGrabHeld = true;
    CatchBufferRemaining = CatchBufferSeconds;
    TryCatch();
}

void AJXDesktopCharacter::PrepareForStreamedWorldSwitch()
{
    if (IsValid(HeldBall)) HeldBall->ReleaseWithoutThrow();
    HeldBall = nullptr;
    bGrabHeld = false;
    CatchBufferRemaining = 0.f;
    if (IsValid(ActiveCore)) ActiveCore->EndHandInteraction();
    ActiveCore = nullptr;
    bStabilizeHeld = false;
    if (LeftHandMarker) LeftHandMarker->SetVisibility(false);
    bSuppressPortalUntilClear = true;
}

void AJXDesktopCharacter::StabilizePressed()
{
    if (IsValid(HeldBall) || bGrabHeld || IsCombatPaused()) return;
    bStabilizeHeld = true;
    LeftHandMarker->SetVisibility(true);
}

void AJXDesktopCharacter::StabilizeReleased()
{
    bStabilizeHeld = false;
    LeftHandMarker->SetVisibility(false);
    if (IsValid(ActiveCore)) ActiveCore->EndHandInteraction();
    ActiveCore = nullptr;
}

bool AJXDesktopCharacter::HasActiveCore() const
{
    return IsValid(ActiveCore);
}

void AJXDesktopCharacter::UpdateStabilize(float DeltaSeconds)
{
    const FVector Left = SimulatedLeftHand->GetComponentLocation();
    const FVector Right = SimulatedHand->GetComponentLocation();
    if (!IsValid(ActiveCore))
    {
        float Best = TNumericLimits<float>::Max();
        for (TActorIterator<AJXStabilityCore> It(GetWorld()); It; ++It)
        {
            if (It->State == EJXCoreState::Locked || It->State == EJXCoreState::Injected || !It->AreHandsInRange(Left, Right)) continue;
            const float Distance = FVector::DistSquared(It->GetActorLocation(), (Left + Right) * .5f);
            if (Distance < Best) { Best = Distance; ActiveCore = *It; }
        }
    }
    if (IsValid(ActiveCore))
    {
        ActiveCore->UpdateHands(Left, Right, DeltaSeconds);
        if (ActiveCore->State == EJXCoreState::Injected || (ActiveCore->State == EJXCoreState::Unstable && !ActiveCore->AreHandsInRange(Left, Right))) ActiveCore = nullptr;
    }
}

void AJXDesktopCharacter::TryCatch()
{
    if (IsValid(HeldBall)) return;
    ABWEnergyBall* Nearest = nullptr;
    float Best = TNumericLimits<float>::Max();
    for (TActorIterator<ABWEnergyBall> It(GetWorld()); It; ++It)
    {
        if (It->State != EBWBallState::Incoming || !It->IsInCatchRange(SimulatedHand)) continue;
        const float D = FVector::DistSquared(It->GetActorLocation(), SimulatedHand->GetComponentLocation());
        if (D < Best) { Best = D; Nearest = *It; }
    }
    TryCatchBall(Nearest);
}

bool AJXDesktopCharacter::TryCatchBall(ABWEnergyBall* Ball)
{
    if (AJXRhythmStage::IsRhythmWorld(GetWorld())) return false;
    if (!IsValid(Ball) || IsCombatPaused() || IsValid(HeldBall) || !bGrabHeld || CatchBufferRemaining <= 0.f) return false;
    if (!Ball->TryGrab(SimulatedHand)) return false;
    HeldBall = Ball;
    return true;
}

FVector AJXDesktopCharacter::AssistedThrowDirection() const
{
    return AssistedThrowDirection(Camera->GetForwardVector(), Camera->GetComponentLocation(),
        SimulatedHand->GetComponentLocation(), HeldBall);
}

FVector AJXDesktopCharacter::AssistedThrowDirection(const FVector& Forward, const FVector& Eye, const FVector& Hand,
    const AActor* Ball) const
{
    if (AimAssistHalfAngle <= 0.f) return Forward;
    float BestDot = FMath::Cos(FMath::DegreesToRadians(AimAssistHalfAngle));
    FVector Direction = Forward;
    for (TActorIterator<ABWBallEmitter> It(GetWorld()); It; ++It)
    {
        if (It->IsHidden() || !It->bThemeActive || It->Health <= 0.f || !It->GetActorEnableCollision() ||
            !It->GetLevel() || !It->GetLevel()->bIsVisible) continue;
        const FVector Center = It->Visual->Bounds.Origin;
        const float Dot = FVector::DotProduct(Forward,(Center-Eye).GetSafeNormal());
        if (Dot <= BestDot) continue;
        FCollisionQueryParams Query(SCENE_QUERY_STAT(JXReturnAim),false,this);
        if (IsValid(Ball)) Query.AddIgnoredActor(Ball);
        FHitResult Hit;
        if (GetWorld()->LineTraceSingleByChannel(Hit,Hand,Center,ECC_Visibility,Query) && Hit.GetActor() != *It) continue;
        BestDot = Dot;
        Direction = (Center-Hand).GetSafeNormal();
    }
    return Direction;
}

void AJXDesktopCharacter::GrabReleased()
{
    bGrabHeld = false;
    CatchBufferRemaining = 0.f;
    if (IsValid(HeldBall)) HeldBall->Throw(AssistedThrowDirection(), ThrowSpeed);
    HeldBall = nullptr;
}

void AJXDesktopCharacter::ReturnToHub()
{
    if (AJXRhythmStage::IsRhythmWorld(GetWorld()))
    {
        if (AJXRhythmStage* Stage = AJXRhythmStage::Find(GetWorld())) Stage->ReturnToSelection();
        return;
    }
    if (IsValid(HeldBall)) HeldBall->ReleaseWithoutThrow();
    HeldBall = nullptr;
    if (TActorIterator<AJXAlignedWorld> It{GetWorld()}; It)
    {
        if (It->Area == EJXPrototypeArea::Hub) return;
        UGameInstance* Instance = GetGameInstance();
        UJXTravelSubsystem* AlignedTravel = Instance ? Instance->GetSubsystem<UJXTravelSubsystem>() : nullptr;
        if (AlignedTravel) AlignedTravel->TravelTo(Cast<APlayerController>(GetController()), It->RealityMap, true);
        return;
    }
    if (TActorIterator<AJXRealityWorldManager> It{GetWorld()}; It)
    {
        It->SetTheme(EJXPrototypeArea::Hub);
        return;
    }
    for (TActorIterator<AJXPrototypeWorld> It(GetWorld()); It; ++It)
    {
        if (It->WorldArea == EJXPrototypeArea::LegacyAll)
        {
            TeleportTo(FVector(0.f, 0.f, 96.f), GetActorRotation(), false, true);
            return;
        }
    }
    UGameInstance* GameInstance = GetGameInstance();
    UJXTravelSubsystem* Travel = GameInstance ? GameInstance->GetSubsystem<UJXTravelSubsystem>() : nullptr;
    if (Travel) Travel->TravelTo(Cast<APlayerController>(GetController()), HubMap);
}

void AJXDesktopCharacter::RhythmStrike()
{
    if (AJXRhythmStage* Stage = AJXRhythmStage::Find(GetWorld())) Stage->DesktopStrike();
}

void AJXDesktopCharacter::RhythmConfirm()
{
    if (AJXRhythmStage* Stage = AJXRhythmStage::Find(GetWorld())) Stage->Confirm();
}

void AJXDesktopCharacter::RhythmPause()
{
    if (AJXRhythmStage* Stage = AJXRhythmStage::Find(GetWorld())) Stage->TogglePause();
}
