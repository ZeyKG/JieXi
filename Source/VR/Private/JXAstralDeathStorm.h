#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "JXAstralDeathStorm.generated.h"

class UProceduralMeshComponent;
class UPostProcessComponent;
class UMaterialInstanceDynamic;
class UStaticMeshComponent;

// The host concert advances this effect on the same clock as the death animation.
UCLASS(NotBlueprintable, Transient)
class AJXAstralDeathStorm : public AActor
{
    GENERATED_BODY()
public:
    AJXAstralDeathStorm();
    void Advance(double Age, const FVector& Eye, double FloorZ);
private:
    void BuildStrikes(int32 Stage, const FVector& Eye, double FloorZ);
    UPROPERTY() TObjectPtr<UProceduralMeshComponent> Lightning;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> Atmosphere;
    UPROPERTY() TObjectPtr<UPostProcessComponent> Fringe;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> ArcMaterial;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> SkyMaterial;
    FRandomStream Random;
    int32 StrikeIndex = INDEX_NONE;
};
