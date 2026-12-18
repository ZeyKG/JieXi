#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "JXMobileArena.generated.h"

// Authored by Tools/PICO/bake_city.py in the mobile lighting level only.
// The component must exist when Lightmass builds its per-instance UV biases.
UCLASS()
class AJXArenaBlock : public AActor
{
    GENERATED_BODY()
public:
    AJXArenaBlock();
private:
    UPROPERTY(VisibleAnywhere)
    TObjectPtr<class UInstancedStaticMeshComponent> Buildings;
};
