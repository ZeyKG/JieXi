#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "BWEnergyBall.generated.h"

class USphereComponent;
class UStaticMeshComponent;
class UProjectileMovementComponent;
class USceneComponent;

UENUM(BlueprintType)
enum class EBWBallState : uint8 { Incoming, Held, Thrown };

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FBWBallImpact, AActor*, OtherActor);

/** Single-player prototype projectile. Visuals and gameplay values are editable on instances/subclasses. */
UCLASS(Blueprintable)
class VR_API ABWEnergyBall : public AActor
{
    GENERATED_BODY()
public:
    ABWEnergyBall();
    virtual void BeginPlay() override;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Ball") TObjectPtr<USphereComponent> Collision;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Ball") TObjectPtr<UStaticMeshComponent> Visual;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Ball") TObjectPtr<UProjectileMovementComponent> Movement;
    /** Grab volume around the hand, tested for overlap with the sphere's own radius. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ball", meta=(ClampMin="0.0")) float CatchRadius = 18.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ball", meta=(ClampMin="0.0")) float IncomingSpeed = 550.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ball", meta=(ClampMin="0.0")) float ThrowSpeed = 1600.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ball", meta=(ClampMin="0.0")) float Damage = 1.f;
    /** Incoming balls are recycled after this many seconds. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ball", meta=(ClampMin="0.1")) float FlightLifetime = 15.f;
    /** Zero means thrown balls do not expire by time; collision still stops them. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ball", meta=(ClampMin="0.0")) float ThrownLifetime = 0.f;
    /** No throw timer, gravity drop, max-speed clamp or world-bounds range cutoff. Scene hits still resolve normally. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ball") bool bUnlimitedThrowRange = true;
    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category="Ball") EBWBallState State = EBWBallState::Incoming;
    UPROPERTY(BlueprintAssignable, Category="Ball") FBWBallImpact OnImpact;

    UFUNCTION(BlueprintCallable, Category="Ball") void LaunchTowards(FVector Target);
    UFUNCTION(BlueprintCallable, Category="Ball") bool TryGrab(USceneComponent* Hand);
    UFUNCTION(BlueprintPure, Category="Ball") bool IsInCatchRange(USceneComponent* Hand) const;
    /** Direction can include tracked hand velocity; speed is adjustable independently. */
    UFUNCTION(BlueprintCallable, Category="Ball") void Throw(FVector Direction, float SpeedOverride = 0.f);
    UFUNCTION(BlueprintCallable, Category="Ball") void ReleaseWithoutThrow();

private:
    UFUNCTION() void HandleHit(UPrimitiveComponent* HitComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp, FVector NormalImpulse, const FHitResult& Hit);
};
