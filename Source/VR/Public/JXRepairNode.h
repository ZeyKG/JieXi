#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "JXPrototypeWorld.h"
#include "JXRepairNode.generated.h"

class UStaticMeshComponent;
class UTextRenderComponent;
class AJXStabilityCore;

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FJXRepairCompleted);

/** Editable target for a stable core. Art can be changed on the Visual component. */
UCLASS(Blueprintable)
class VR_API AJXRepairNode : public AActor
{
    GENERATED_BODY()
public:
    AJXRepairNode();
    virtual void BeginPlay() override;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="JX|Repair") TObjectPtr<UStaticMeshComponent> Visual;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="JX|Repair") TObjectPtr<UTextRenderComponent> StatusText;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Repair") EJXPrototypeArea Area = EJXPrototypeArea::City;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Repair", meta=(ClampMin="0.0")) float InjectionRadius = 80.f;
    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category="JX|Repair") bool bRepaired = false;
    UPROPERTY(BlueprintAssignable, Category="JX|Repair") FJXRepairCompleted OnRepairCompleted;
    UPROPERTY(BlueprintAssignable, Category="JX|Repair") FJXRepairCompleted OnRepairReset;
    UFUNCTION(BlueprintCallable, Category="JX|Repair") bool TryInject(AJXStabilityCore* Core);
    UFUNCTION(BlueprintCallable, Category="JX|Repair") void ResetForRetry();
};
