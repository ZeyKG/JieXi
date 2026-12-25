#include "JXStabilityCore.h"
#include "BWBallEmitter.h"
#include "JXRepairNode.h"
#include "JXWorldProgressSubsystem.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "UObject/ConstructorHelpers.h"

AJXStabilityCore::AJXStabilityCore()
{
    PrimaryActorTick.bCanEverTick = false;
    Visual = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Visual"));
    SetRootComponent(Visual);
    Visual->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    if (Sphere.Succeeded()) Visual->SetStaticMesh(Sphere.Object);
    Visual->SetRelativeScale3D(FVector(.55f));
    StatusText = CreateDefaultSubobject<UTextRenderComponent>(TEXT("StatusText"));
    StatusText->SetupAttachment(Visual);
    StatusText->SetRelativeLocation(FVector(0.f, 0.f, 90.f));
    StatusText->SetHorizontalAlignment(EHTA_Center);
    StatusText->SetWorldSize(24.f);
}

void AJXStabilityCore::BeginPlay()
{
    Super::BeginPlay();
    if (!bInitialTransformCaptured) { InitialTransform=GetActorTransform(); bInitialTransformCaptured=true; }
    UGameInstance* GI = GetGameInstance();
    UJXWorldProgressSubsystem* Progress = GI ? GI->GetSubsystem<UJXWorldProgressSubsystem>() : nullptr;
    if (!IsValid(TargetNode))
    {
        UE_LOG(LogTemp, Warning, TEXT("JX core %s has no repair node; stabilization is available, but injection cannot complete."), *GetNameSafe(this));
    }
    if (IsValid(TargetNode) && Progress && Progress->IsRepaired(TargetNode->Area))
    {
        // The guardian is level-authored and may already have started its fire timer.
        // Fire() checks the enabled flag, so this also works if its BeginPlay runs later.
        if (IsValid(RequiredEnemy) && RequiredEnemy->GetWorld() == GetWorld())
        {
            RequiredEnemy->SetEmitterEnabled(false);
            RequiredEnemy->SetActorEnableCollision(false);
            RequiredEnemy->SetActorHiddenInGame(true);
        }
        SetCoreState(EJXCoreState::Injected);
        SetActorHiddenInGame(true);
        return;
    }
    if (IsValid(RequiredEnemy))
    {
        SetCoreState(EJXCoreState::Locked);
        RequiredEnemy->OnDefeated.AddUniqueDynamic(this, &AJXStabilityCore::UnlockAfterDefeat);
    }
    else { SetCoreState(EJXCoreState::Unstable); RefreshText(); }
}

void AJXStabilityCore::SetCoreState(EJXCoreState NewState)
{
    if (State == NewState) return;
    State = NewState;
    RefreshText();
    OnStateChanged.Broadcast(State);
}

void AJXStabilityCore::RefreshText()
{
    SetActorHiddenInGame(State==EJXCoreState::Injected || (bHideWhileLocked && State==EJXCoreState::Locked));
    const TCHAR* Text = bTrackedPlay ? TEXT("BRING BOTH HANDS CLOSE") : TEXT("HOLD F: STABILIZE");
    switch (State)
    {
        case EJXCoreState::Locked: Text = TEXT("DEFEAT GUARDIAN"); break;
        case EJXCoreState::Stabilizing: Text = TEXT("STABILIZING"); break;
        case EJXCoreState::Stable: Text = TEXT("CARRY TO NODE"); break;
        case EJXCoreState::Injected: Text = TEXT("REPAIRED"); break;
        default: break;
    }
    StatusText->SetText(FText::FromString(Text));
}

void AJXStabilityCore::UnlockAfterDefeat()
{
    if (State == EJXCoreState::Locked) SetCoreState(EJXCoreState::Unstable);
}

bool AJXStabilityCore::AreHandsInRange(FVector Left, FVector Right) const
{
    const float RadiusSquared = FMath::Square(FMath::Max(0.f, HandRadius));
    return FVector::DistSquared(Left, GetActorLocation()) <= RadiusSquared && FVector::DistSquared(Right, GetActorLocation()) <= RadiusSquared;
}

void AJXStabilityCore::UpdateHands(FVector Left, FVector Right, float DeltaSeconds)
{
    if (State == EJXCoreState::Locked || State == EJXCoreState::Injected) return;
    if (State == EJXCoreState::Stable)
    {
        SetActorLocation((Left + Right) * .5f, false, nullptr, ETeleportType::TeleportPhysics);
        if (IsValid(TargetNode)) TargetNode->TryInject(this);
        return;
    }
    if (!AreHandsInRange(Left, Right)) { EndHandInteraction(); return; }
    SetCoreState(EJXCoreState::Stabilizing);
    StabilizeProgress = FMath::Clamp(StabilizeProgress + FMath::Max(0.f, DeltaSeconds) / FMath::Max(.01f, StabilizeSeconds), 0.f, 1.f);
    StatusText->SetText(FText::FromString(FString::Printf(TEXT("STABILIZING %d%%"), FMath::RoundToInt(StabilizeProgress * 100.f))));
    if (StabilizeProgress >= 1.f) SetCoreState(EJXCoreState::Stable);
}

void AJXStabilityCore::EndHandInteraction()
{
    if (State == EJXCoreState::Stabilizing) { StabilizeProgress = 0.f; SetCoreState(EJXCoreState::Unstable); }
}

void AJXStabilityCore::MarkInjected()
{
    SetCoreState(EJXCoreState::Injected);
    SetActorHiddenInGame(true);
}

void AJXStabilityCore::PlaceForTrackedPlay(const FVector& Location, const FRotator& Rotation)
{
    bTrackedPlay = true;
    SetActorLocationAndRotation(Location, Rotation, false, nullptr, ETeleportType::TeleportPhysics);
    InitialTransform = GetActorTransform();
    bInitialTransformCaptured = true;
    RefreshText();
}

void AJXStabilityCore::ResetForRetry()
{
    if (bInitialTransformCaptured) SetActorTransform(InitialTransform,false,nullptr,ETeleportType::TeleportPhysics);
    SetActorHiddenInGame(false);
    StabilizeProgress = 0.f;
    State = IsValid(RequiredEnemy) ? EJXCoreState::Locked : EJXCoreState::Unstable;
    if (IsValid(RequiredEnemy)) RequiredEnemy->OnDefeated.AddUniqueDynamic(this,&AJXStabilityCore::UnlockAfterDefeat);
    RefreshText();
    OnStateChanged.Broadcast(State);
}
