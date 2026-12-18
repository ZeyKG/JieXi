#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "JXPrototypeWorld.h"
#include "JXAlignedWorld.generated.h"

/** Per-level metadata for aligned reality/world maps. Geometry is authored in the level. */
UCLASS(Blueprintable)
class VR_API AJXAlignedWorld : public AActor
{
    GENERATED_BODY()
public:
    AJXAlignedWorld();
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Aligned World") EJXPrototypeArea Area = EJXPrototypeArea::Hub;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Aligned World") TSoftObjectPtr<UWorld> RealityMap;
};
