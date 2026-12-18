#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "JXStabilityCore.generated.h"

class UStaticMeshComponent;
class UTextRenderComponent;
class ABWBallEmitter;
class AJXRepairNode;

UENUM(BlueprintType)
enum class EJXCoreState : uint8 { Locked, Unstable, Stabilizing, Stable, Injected };
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FJXCoreStateChanged, EJXCoreState, NewState);

/** Two-hand interaction accepts world-space positions from desktop or XR adapters. */
UCLASS(Blueprintable)
class VR_API AJXStabilityCore : public AActor
{
    GENERATED_BODY()
public:
    AJXStabilityCore();
    virtual void BeginPlay() override;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="JX|Core") TObjectPtr<UStaticMeshComponent> Visual;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="JX|Core") TObjectPtr<UTextRenderComponent> StatusText;
    UPROPERTY(EditInstanceOnly, BlueprintReadWrite, Category="JX|Core") TObjectPtr<ABWBallEmitter> RequiredEnemy;
    UPROPERTY(EditInstanceOnly, BlueprintReadWrite, Category="JX|Core") TObjectPtr<AJXRepairNode> TargetNode;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Core", meta=(ClampMin="0.0")) float HandRadius = 25.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Core", meta=(ClampMin="0.01")) float StabilizeSeconds = 0.35f;
    /** Keep the gameplay actor editable, but reveal its orb only after its guardian is defeated. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Core") bool bHideWhileLocked = true;
    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category="JX|Core") EJXCoreState State = EJXCoreState::Unstable;
    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category="JX|Core") float StabilizeProgress = 0.f;
    UPROPERTY(BlueprintAssignable, Category="JX|Core") FJXCoreStateChanged OnStateChanged;
    /** Call each frame with both valid tracked hand positions while interaction is active. */
    UFUNCTION(BlueprintCallable, Category="JX|Core") void UpdateHands(FVector Left, FVector Right, float DeltaSeconds);
    UFUNCTION(BlueprintCallable, Category="JX|Core") void EndHandInteraction();
    UFUNCTION(BlueprintPure, Category="JX|Core") bool AreHandsInRange(FVector Left, FVector Right) const;
    UFUNCTION(BlueprintCallable, Category="JX|Core") void MarkInjected();
    UFUNCTION(BlueprintCallable, Category="JX|Core") void ResetForRetry();
    void PlaceForTrackedPlay(const FVector& Location, const FRotator& Rotation);
private:
    FTransform InitialTransform;
    bool bInitialTransformCaptured = false;
    bool bTrackedPlay = false;
    UFUNCTION() void UnlockAfterDefeat();
    void SetCoreState(EJXCoreState NewState);
    void RefreshText();
};
