#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "JXCityThrowPreview.generated.h"

class USkeletalMeshComponent;
class UStaticMeshComponent;
class UNiagaraComponent;
class UCurveFloat;
class UAnimSequence;

// Standalone rehearsal. The level tags let the artist freely move the car, mage and target.
UCLASS()
class VR_API AJXCityThrowPreview : public AActor
{
    GENERATED_BODY()
public:
    AJXCityThrowPreview();
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void Tick(float DeltaSeconds) override;

    UPROPERTY(EditAnywhere, Category="Throw") TObjectPtr<UCurveFloat> Timing;
    UPROPERTY(EditAnywhere, Category="Throw", meta=(ClampMin="0.05", ClampMax="2.0")) float PlayRate = 1.f;
    UPROPERTY(EditAnywhere, Category="Throw") bool bAlternateHeavy = true;
    UPROPERTY(EditAnywhere, Category="Throw") bool bHeavyFirst = false;
    UPROPERTY(EditAnywhere, Category="Throw") bool bAlternateSides = true;
    UPROPERTY(EditAnywhere, Category="Throw", meta=(ClampMin="0.0", ClampMax="2.0")) float SpinScale = 1.f;
private:
    UPROPERTY(Transient) TObjectPtr<USkeletalMeshComponent> Body;
    UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> Car;
    UPROPERTY(Transient) TObjectPtr<UNiagaraComponent> Smoke;
    TArray<TWeakObjectPtr<UNiagaraComponent>> Flames;
    UPROPERTY(Transient) TObjectPtr<UNiagaraComponent> Staff;
    UPROPERTY(Transient) TObjectPtr<UAnimSequence> Idle;
    UPROPERTY(Transient) TObjectPtr<AActor> Target;
    FTransform Hover;
    double Clock = 0.;
    int32 Cycle = -1;
    bool bRefracting = false;
};
