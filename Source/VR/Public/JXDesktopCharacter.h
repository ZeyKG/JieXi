#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "JXDesktopCharacter.generated.h"

class UCameraComponent;
class USceneComponent;
class UStaticMeshComponent;
class ABWEnergyBall;
class AJXStabilityCore;
class UJXHealthComponent;
class UJXHealthBarComponent;
class UUserWidget;

UENUM(BlueprintType)
enum class EJXRecoveryState : uint8 { Active, Recovering, AwaitingRetry };
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FJXRecoveryChanged, EJXRecoveryState, NewState);

/** Keyboard/mouse simulation; gameplay objects do not depend on XR plugins. */
UCLASS(Blueprintable)
class VR_API AJXDesktopCharacter : public ACharacter
{
    GENERATED_BODY()
public:
    AJXDesktopCharacter();
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual float TakeDamage(float DamageAmount, const FDamageEvent& DamageEvent, AController* EventInstigator, AActor* DamageCauser) override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult) override;
    virtual void SetupPlayerInputComponent(UInputComponent* Input) override;
    UFUNCTION(BlueprintCallable, Category="JX|Travel") void ReturnToHub();
    UFUNCTION(BlueprintCallable, Category="JX|Combat") virtual bool TryCatchBall(ABWEnergyBall* Ball);
    UFUNCTION(BlueprintPure, Category="JX|Combat") FVector GetThrowDirection() const { return AssistedThrowDirection(); }
    UFUNCTION(BlueprintCallable, Category="JX|Recovery") void ResumeEncounter();
    UFUNCTION(BlueprintPure, Category="JX|Recovery") bool IsCombatPaused() const { return RecoveryState != EJXRecoveryState::Active; }
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="JX|Health") TObjectPtr<UJXHealthComponent> Shield;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="JX|Health") TObjectPtr<UJXHealthBarComponent> ShieldDisplay;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Health") TSubclassOf<UUserWidget> HealthBarWidgetClass;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Recovery", meta=(ClampMin="0.1")) float RecoverySeconds = 2.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Recovery", meta=(ClampMin="0")) float RetryProtectionSeconds = 3.f;
    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category="JX|Recovery") EJXRecoveryState RecoveryState = EJXRecoveryState::Active;
    UPROPERTY(BlueprintAssignable, Category="JX|Recovery") FJXRecoveryChanged OnRecoveryChanged;
    /** XR/MR adapter fades only virtual content; this event never moves the tracked origin. */
    UFUNCTION(BlueprintImplementableEvent, Category="JX|Recovery") void OnRecoveryVisualRequested(bool bShowReality);
    /** Release references to actors in a streaming level before it is hidden. */
    virtual void PrepareForStreamedWorldSwitch();
    virtual bool UsesTrackedXR() const { return false; }
    /** Suppresses portal crossings until the newly arrived pawn clears every doorway. */
    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category="JX|Travel") bool bSuppressPortalUntilClear = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="JX|Desktop") TObjectPtr<UCameraComponent> Camera;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="JX|Desktop") TObjectPtr<USceneComponent> SimulatedHand;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="JX|Desktop") TObjectPtr<UStaticMeshComponent> HandMarker;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="JX|Desktop") TObjectPtr<USceneComponent> SimulatedLeftHand;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="JX|Desktop") TObjectPtr<UStaticMeshComponent> LeftHandMarker;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Travel") TSoftObjectPtr<UWorld> HubMap;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Desktop", meta=(ClampMin="0")) float ThrowSpeed = 1600.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Desktop", meta=(ClampMin="0")) float MouseSensitivity = 0.12f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Desktop", meta=(ClampMin="0")) float CatchBufferSeconds = 0.3f;
    /** Assist only visible guardians near the gaze ray, with no distance cutoff. Zero disables. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Desktop", meta=(ClampMin="0", ClampMax="45")) float AimAssistHalfAngle = 8.f;

protected:
    void LeaveEncounterRecovery();
    void UpdateStabilize(float DeltaSeconds);
    void StabilizeReleased();
    bool HasActiveCore() const;
    FVector AssistedThrowDirection(const FVector& Forward, const FVector& Eye, const FVector& Hand,
        const AActor* Ball) const;

private:
    UPROPERTY() TObjectPtr<ABWEnergyBall> HeldBall;
    UPROPERTY() TObjectPtr<AJXStabilityCore> ActiveCore;
    float CatchBufferRemaining = 0.f;
    bool bGrabHeld = false;
    bool bStabilizeHeld = false;
    bool bRhythmWalking = false;
    FTimerHandle RecoveryTimer;
    UFUNCTION() void HandleShieldDepleted();
    UFUNCTION() void HandleShieldChanged(float Current, float Maximum);
    void FinishRecovery();
    void ActivateEncounter();
    FVector AssistedThrowDirection() const;
    void TryCatch();
    void GrabPressed();
    void GrabReleased();
    void StabilizePressed();
    void RhythmStrike();
    void RhythmConfirm();
    void RhythmPause();
};
