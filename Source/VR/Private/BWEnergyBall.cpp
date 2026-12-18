#include "BWEnergyBall.h"
#include "JXBallMovementComponent.h"
#include "JXDesktopCharacter.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/ProjectileMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "UObject/ConstructorHelpers.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

ABWEnergyBall::ABWEnergyBall()
{
    PrimaryActorTick.bCanEverTick = false;
    Collision = CreateDefaultSubobject<USphereComponent>(TEXT("Collision"));
    SetRootComponent(Collision);
    Collision->InitSphereRadius(18.f);
    Collision->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    Collision->SetCollisionObjectType(ECC_WorldDynamic);
    Collision->SetCollisionResponseToAllChannels(ECR_Block);
    Collision->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
    Collision->OnComponentHit.AddDynamic(this, &ABWEnergyBall::HandleHit);
    Visual = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Visual"));
    Visual->SetupAttachment(Collision);
    Visual->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    if (Sphere.Succeeded()) Visual->SetStaticMesh(Sphere.Object);
    Visual->SetRelativeScale3D(FVector(0.36f));
    Movement = CreateDefaultSubobject<UJXBallMovementComponent>(TEXT("Movement"));
    Movement->UpdatedComponent = Collision;
    Movement->ProjectileGravityScale = 0.f;
    Movement->bRotationFollowsVelocity = true;
    Movement->InitialSpeed = 0.f;
    Movement->MaxSpeed = 0.f;
}

void ABWEnergyBall::BeginPlay()
{
    Super::BeginPlay();
    // Previous Blueprint component defaults ignored pawns; migrate runtime response.
    Collision->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
}

void ABWEnergyBall::LaunchTowards(FVector Target)
{
    State = EBWBallState::Incoming;
    if (AActor* Source = GetOwner()) Collision->IgnoreActorWhenMoving(Source, true);
    Movement->Velocity = (Target - GetActorLocation()).GetSafeNormal() * IncomingSpeed;
    Movement->Activate(true);
    SetLifeSpan(FlightLifetime);
}

bool ABWEnergyBall::TryGrab(USceneComponent* Hand)
{
    if (State != EBWBallState::Incoming || !IsInCatchRange(Hand)) return false;
    if (APawn* Thrower = Cast<APawn>(Hand->GetOwner())) SetInstigator(Thrower);
    State = EBWBallState::Held;
    SetLifeSpan(0.f);
    Movement->StopMovementImmediately();
    Movement->Deactivate();
    Collision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    AttachToComponent(Hand, FAttachmentTransformRules::SnapToTargetNotIncludingScale);
    return true;
}

bool ABWEnergyBall::IsInCatchRange(USceneComponent* Hand) const
{
    if (!IsValid(Hand)) return false;
    const FVector End = GetActorLocation();
    const FVector Start = End - (Movement && GetWorld() ? Movement->Velocity * GetWorld()->GetDeltaSeconds() : FVector::ZeroVector);
    // Test overlap of the hand's grab volume with the physical ball, rather
    // than requiring the ball centre to enter the hand volume. Body-centred
    // shots can then be intercepted by a naturally offset hand in front.
    const float CombinedRadius = FMath::Max(0.f,CatchRadius)+(Collision?Collision->GetScaledSphereRadius():0.f);
    return FVector::DistSquared(Hand->GetComponentLocation(), FMath::ClosestPointOnSegment(Hand->GetComponentLocation(), Start, End)) <= FMath::Square(CombinedRadius);
}

void ABWEnergyBall::Throw(FVector Direction, float SpeedOverride)
{
    if (State != EBWBallState::Held) return;
    State = EBWBallState::Thrown;
    DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
    if (AActor* Source = GetOwner()) Collision->IgnoreActorWhenMoving(Source, false);
    if (APawn* Thrower = GetInstigator()) Collision->IgnoreActorWhenMoving(Thrower, true);
    Collision->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    Movement->SetUpdatedComponent(Collision);
    if (bUnlimitedThrowRange) { Movement->ProjectileGravityScale = 0.f; Movement->MaxSpeed = 0.f; }
    const FVector UnitDirection = Direction.GetSafeNormal();
    Movement->Velocity = (UnitDirection.IsNearlyZero() ? GetActorForwardVector() : UnitDirection) * (SpeedOverride > 0.f ? SpeedOverride : ThrowSpeed);
    Movement->Activate(true);
    SetLifeSpan(bUnlimitedThrowRange ? 0.f : ThrownLifetime);
}

void ABWEnergyBall::ReleaseWithoutThrow()
{
    if (State == EBWBallState::Held) Destroy();
}

void ABWEnergyBall::HandleHit(UPrimitiveComponent*, AActor* OtherActor, UPrimitiveComponent*, FVector, const FHitResult&)
{
    if (!IsValid(OtherActor) || OtherActor == this || State == EBWBallState::Held) return;
    if (State == EBWBallState::Incoming)
    {
        // A fast sphere can cross the hand and body in one movement update.
        if (AJXDesktopCharacter* Player = Cast<AJXDesktopCharacter>(OtherActor))
            if (Player->TryCatchBall(this)) return;
        if (OtherActor->IsA<APawn>()) UGameplayStatics::ApplyDamage(OtherActor, Damage, GetInstigatorController(), this, nullptr);
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("JXSmoke")))
        UE_LOG(LogTemp, Display, TEXT("JX_SPLIT_DIAG ball hit %s at %s state=%d"), *GetNameSafe(OtherActor), *GetActorLocation().ToString(), static_cast<int32>(State));
    if (State == EBWBallState::Thrown) UGameplayStatics::ApplyDamage(OtherActor, Damage, GetInstigatorController(), this, nullptr);
    OnImpact.Broadcast(OtherActor);
    Destroy();
}
