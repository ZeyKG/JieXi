#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "BWBallEmitter.generated.h"

class ABWEnergyBall;
class UStaticMeshComponent;
class USceneComponent;
class UStaticMesh;
class UMaterialInterface;
class UJXHealthBarComponent;
class UUserWidget;
class APawn;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FBWEmitterDamaged, float, RemainingHealth);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FBWEmitterDefeated);

/** Minimal single-player enemy, configurable independently per world. */
UCLASS(Blueprintable)
class VR_API ABWBallEmitter : public AActor
{
    GENERATED_BODY()
public:
    ABWBallEmitter();
    virtual void PostInitializeComponents() override;
    virtual void BeginPlay() override;
    virtual float TakeDamage(float DamageAmount, struct FDamageEvent const& DamageEvent, AController* EventInstigator, AActor* DamageCauser) override;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Enemy") TObjectPtr<UStaticMeshComponent> Visual;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Enemy") TObjectPtr<USceneComponent> Muzzle;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Enemy|UI") TObjectPtr<UJXHealthBarComponent> HealthBar;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Enemy|UI") TSubclassOf<UUserWidget> HealthBarWidgetClass;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Enemy") TSubclassOf<ABWEnergyBall> BallClass;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Enemy|Appearance") TObjectPtr<UStaticMesh> BallMesh;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Enemy|Appearance") TObjectPtr<UMaterialInterface> BallMaterial;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Enemy", meta=(ClampMin="0.1")) float FireInterval = 3.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Enemy", meta=(ClampMin="0.0")) float Health = 3.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Enemy", meta=(ClampMin="0.0")) float IncomingSpeed = 550.f;
    /** Current tuning: the previous 2x setting increased by a further 30 percent. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Enemy", meta=(ClampMin="0.0")) float IncomingSpeedMultiplier = 2.6f;
    /** Height inside the body capsule, clamped to its central cylinder. Never follows gaze or hands. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Enemy|Aiming") float BodyAimHeight = 40.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Enemy|Feedback", meta=(ClampMin="0.01")) float HitFlashDuration = 0.15f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Enemy|Recovery") bool bRespawnAfterDefeat = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Enemy|Recovery", meta=(ClampMin="0.1")) float RespawnDelay = 5.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Enemy") bool bAutoFire = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Enemy") bool bEmitterEnabled = true;
    /** Separate from the enemy's own enable/respawn state so hidden themes never fire. */
    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category="Enemy") bool bThemeActive = true;
    /** Zero disables the distance restriction. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Enemy", meta=(ClampMin="0.0")) float MaxTargetDistance = 2500.f;
    UPROPERTY(BlueprintAssignable, Category="Enemy") FBWEmitterDamaged OnDamaged;
    UPROPERTY(BlueprintAssignable, Category="Enemy") FBWEmitterDefeated OnDefeated;
    UPROPERTY(BlueprintAssignable, Category="Enemy") FBWEmitterDefeated OnEncounterReset;
    UFUNCTION(BlueprintCallable, Category="Enemy|Recovery") void ResetForRetry();
    UFUNCTION(BlueprintPure, Category="Enemy") bool IsDefeated() const { return bDefeated; }
    UFUNCTION(BlueprintCallable, Category="Enemy") void Fire();
    UFUNCTION(BlueprintPure, Category="Enemy|Aiming") FVector GetBodyAimPoint(const APawn* Player) const;
    UFUNCTION(BlueprintPure, Category="Enemy") float GetEffectiveIncomingSpeed() const { return FMath::Max(0.f, IncomingSpeed) * FMath::Max(0.f, IncomingSpeedMultiplier); }
    UFUNCTION(BlueprintPure, Category="Enemy") float GetMaxHealth() const { return StartingHealth; }
    UFUNCTION(BlueprintCallable, Category="Enemy") void SetEmitterEnabled(bool bEnabled) { bEmitterEnabled = bEnabled; }
    UFUNCTION(BlueprintCallable, Category="Enemy") void SetThemeActive(bool bActive) { bThemeActive = bActive; }
private:
    FTimerHandle FireTimer;
    FTimerHandle HitFlashTimer;
    FTimerHandle RespawnTimer;
    float StartingHealth = 3.f;
    bool bDefeated = false;
    bool bEnabledBeforeDefeat = true;
    bool bInitialStateCaptured = false;
    bool bInitialEmitterEnabled = true;
    bool bLoggedXRFire = false;
    FName LastXRFireBlock;
    ECollisionEnabled::Type InitialCollision = ECollisionEnabled::QueryAndPhysics;
    void LogXRFireBlocked(const TCHAR* Reason);
    void StartFiringTimer(float FirstDelay);
    void EndHitFlash();
    void Respawn();
};
