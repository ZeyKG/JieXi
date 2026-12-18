#include "BWBallEmitter.h"
#include "BWEnergyBall.h"
#include "JXHealthBarComponent.h"
#include "JXDesktopCharacter.h"
#include "JXXRCharacter.h"
#include "JXRhythmStage.h"
#include "JXWallConcert.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Engine/Level.h"
#include "Engine/Engine.h"
#include "GameFramework/Pawn.h"
#include "Kismet/GameplayStatics.h"
#include "TimerManager.h"
#include "UObject/ConstructorHelpers.h"

ABWBallEmitter::ABWBallEmitter()
{
    PrimaryActorTick.bCanEverTick = false;
    Visual = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Visual"));
    SetRootComponent(Visual);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (Cube.Succeeded()) Visual->SetStaticMesh(Cube.Object);
    Visual->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    Visual->SetCollisionResponseToAllChannels(ECR_Block);
    Muzzle = CreateDefaultSubobject<USceneComponent>(TEXT("Muzzle"));
    Muzzle->SetupAttachment(Visual);
    Muzzle->SetRelativeLocation(FVector(100.f, 0.f, 0.f));
    BallClass = ABWEnergyBall::StaticClass();
    HealthBar = CreateDefaultSubobject<UJXHealthBarComponent>(TEXT("EnemyHealthBar"));
    HealthBar->SetupAttachment(Visual);
    HealthBar->SetRelativeLocation(FVector(0.f,0.f,110.f));
    HealthBar->SetRelativeScale3D(FVector(.3f));
    HealthBar->bKeepReadableSize = true;
    HealthBar->DisplayLabel = FText::FromString(TEXT("GUARDIAN"));
    HealthBar->BarColor = FLinearColor(1.f,.25f,.12f);
}

void ABWBallEmitter::PostInitializeComponents()
{
    Super::PostInitializeComponents();
    // Capture authored values before a completed repair can disable its guardian.
    if (!bInitialStateCaptured)
    {
        StartingHealth = FMath::Max(Health, .01f);
        bInitialEmitterEnabled = bEmitterEnabled;
        InitialCollision = Visual->GetCollisionEnabled();
        bInitialStateCaptured = true;
    }
}

void ABWBallEmitter::StartFiringTimer(float FirstDelay)
{
    GetWorldTimerManager().ClearTimer(FireTimer);
    if (!AJXRhythmStage::IsRhythmWorld(GetWorld()) && bAutoFire && FireInterval > 0.f)
        GetWorldTimerManager().SetTimer(FireTimer,this,&ABWBallEmitter::Fire,FireInterval,true,FMath::Max(.1f,FirstDelay));
}

void ABWBallEmitter::BeginPlay()
{
    Super::BeginPlay();
    if (GetWorld()->GetAuthGameMode<AJXWallMode>())
    {
        SetEmitterEnabled(false);
        HealthBar->SetVisibility(false);
        return;
    }
    if (HealthBarWidgetClass) { HealthBar->SetWidgetClass(HealthBarWidgetClass); HealthBar->InitWidget(); }
    HealthBar->UpdateHealth(Health,StartingHealth);
    StartFiringTimer(1.f);
}

FVector ABWBallEmitter::GetBodyAimPoint(const APawn* Player) const
{
    if (!IsValid(Player)) return FVector::ZeroVector;
    if (const AJXXRCharacter* XRPlayer = Cast<AJXXRCharacter>(Player))
        return XRPlayer->GetTrackedBodyAim();
    if (const UCapsuleComponent* Capsule = Player->FindComponentByClass<UCapsuleComponent>())
    {
        const float CylinderHalfHeight = FMath::Max(0.f,Capsule->GetScaledCapsuleHalfHeight()-Capsule->GetScaledCapsuleRadius());
        return Capsule->GetComponentLocation()+Capsule->GetUpVector()*FMath::Clamp(BodyAimHeight,-CylinderHalfHeight,CylinderHalfHeight);
    }
    return Player->GetActorLocation();
}

void ABWBallEmitter::Fire()
{
    if (AJXRhythmStage::IsRhythmWorld(GetWorld())) return;
    APawn* Player = UGameplayStatics::GetPlayerPawn(this, 0);
    if (!bThemeActive || !bEmitterEnabled || bDefeated || !IsValid(Player)) return;
    if (!GetLevel() || !GetLevel()->bIsVisible) return;
    const AJXXRCharacter* XRPlayer = Cast<AJXXRCharacter>(Player);
    if (!BallClass)
    {
        if (XRPlayer) LogXRFireBlocked(TEXT("missing projectile class"));
        return;
    }
    if (const AJXDesktopCharacter* Character = Cast<AJXDesktopCharacter>(Player); Character && Character->IsCombatPaused())
    {
        if (XRPlayer) LogXRFireBlocked(TEXT("player recovery"));
        return;
    }
    if (XRPlayer && !XRPlayer->CanReceiveIncomingBall())
    {
        LogXRFireBlocked(TEXT("waiting for tracked head and hand in active theme"));
        return;
    }
    const FVector Target = GetBodyAimPoint(Player);
    const FVector RangeTarget = XRPlayer ? Target : Player->GetActorLocation();
    if (MaxTargetDistance > 0.f && FVector::DistSquared(RangeTarget, GetActorLocation()) > FMath::Square(MaxTargetDistance))
    {
        if (XRPlayer) LogXRFireBlocked(TEXT("tracked player out of range"));
        return;
    }
    FActorSpawnParameters Params;
    Params.Owner = this;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    ABWEnergyBall* Ball = GetWorld()->SpawnActor<ABWEnergyBall>(BallClass, Muzzle->GetComponentLocation(), FRotator::ZeroRotator, Params);
    if (!Ball)
    {
        if (XRPlayer) LogXRFireBlocked(TEXT("projectile spawn failed"));
        return;
    }
    if (BallMesh) Ball->Visual->SetStaticMesh(BallMesh);
    if (BallMaterial) Ball->Visual->SetMaterial(0, BallMaterial);
    Ball->IncomingSpeed = XRPlayer ? XRPlayer->GetIncomingSpeedLimit() : GetEffectiveIncomingSpeed();
    Ball->LaunchTowards(Target);
    if (XRPlayer && (!bLoggedXRFire || !LastXRFireBlock.IsNone()))
    {
        bLoggedXRFire = true;
        LastXRFireBlock = NAME_None;
        UE_LOG(LogTemp, Display, TEXT("JX guardian %s: fired toward tracked chest (distance %.0f cm, speed %.0f cm/s)"),
            *GetName(), FVector::Dist(Ball->GetActorLocation(), Target), Ball->IncomingSpeed);
    }
}

void ABWBallEmitter::LogXRFireBlocked(const TCHAR* Reason)
{
    const FName State(Reason);
    if (LastXRFireBlock == State) return;
    LastXRFireBlock = State;
    UE_LOG(LogTemp, Display, TEXT("JX guardian %s: did not fire (%s)"), *GetName(), Reason);
}

float ABWBallEmitter::TakeDamage(float DamageAmount, FDamageEvent const& DamageEvent, AController* EventInstigator, AActor* DamageCauser)
{
    if (bDefeated) return 0.f;
    const float Applied = Super::TakeDamage(DamageAmount, DamageEvent, EventInstigator, DamageCauser);
    if (Applied <= 0.f) return 0.f;
    Health = FMath::Max(0.f, Health - Applied);
    OnDamaged.Broadcast(Health);
    HealthBar->UpdateHealth(Health,StartingHealth);
    Visual->SetVisibility(false);
    GetWorldTimerManager().SetTimer(HitFlashTimer, this, &ABWBallEmitter::EndHitFlash, FMath::Max(HitFlashDuration, 0.01f), false);
    if (GEngine) GEngine->AddOnScreenDebugMessage(-1, 1.5f, FColor::Yellow, FString::Printf(TEXT("Enemy hit! Health: %.0f"), Health));
    if (Health <= 0.f)
    {
        bDefeated = true;
        bEnabledBeforeDefeat = bEmitterEnabled;
        bEmitterEnabled = false;
        OnDefeated.Broadcast();
        GetWorldTimerManager().ClearTimer(HitFlashTimer);
        GetWorldTimerManager().ClearTimer(FireTimer);
        Visual->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        SetActorHiddenInGame(true);
        SetActorEnableCollision(false);
        if (bRespawnAfterDefeat)
        {
            if (GEngine) GEngine->AddOnScreenDebugMessage(-1, 2.f, FColor::Cyan, TEXT("Enemy defeated. Respawning shortly."));
            GetWorldTimerManager().SetTimer(RespawnTimer, this, &ABWBallEmitter::Respawn, FMath::Max(RespawnDelay, 0.1f), false);
        }
        // Non-respawning guardians remain dormant so an in-place retry can
        // restore the same actor and the core's authored RequiredEnemy link.
    }
    return Applied;
}

void ABWBallEmitter::EndHitFlash()
{
    if (!bDefeated) Visual->SetVisibility(true);
}

void ABWBallEmitter::Respawn()
{
    Health = StartingHealth;
    HealthBar->UpdateHealth(Health,StartingHealth);
    bDefeated = false;
    bEmitterEnabled = bEnabledBeforeDefeat;
    SetActorHiddenInGame(false);
    SetActorEnableCollision(true);
    Visual->SetVisibility(true);
    Visual->SetCollisionEnabled(InitialCollision);
    StartFiringTimer(FireInterval);
    if (GEngine) GEngine->AddOnScreenDebugMessage(-1, 1.5f, FColor::Green, TEXT("Enemy restored."));
}

void ABWBallEmitter::ResetForRetry()
{
    GetWorldTimerManager().ClearTimer(HitFlashTimer);
    GetWorldTimerManager().ClearTimer(RespawnTimer);
    Health = StartingHealth;
    bDefeated = false;
    bEmitterEnabled = bInitialEmitterEnabled;
    bEnabledBeforeDefeat = bInitialEmitterEnabled;
    SetActorHiddenInGame(false);
    SetActorEnableCollision(true);
    Visual->SetVisibility(true,true);
    Visual->SetCollisionEnabled(InitialCollision);
    HealthBar->UpdateHealth(Health,StartingHealth);
    StartFiringTimer(FireInterval);
    OnEncounterReset.Broadcast();
}
