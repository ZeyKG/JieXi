#pragma once
#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "JXMobileCubeFlow.generated.h"

// Runtime adapter for the authored BP_SplineCubeFlow in the mobile wyr instance.
UCLASS(Transient)
class UJXMobileCubeFlow : public UActorComponent
{
    GENERATED_BODY()
public:
    UJXMobileCubeFlow();
    static void BatchBeams(ULevel& Level);
    virtual void BeginPlay() override;

private:
    TWeakObjectPtr<class USplineComponent> Path;
    TWeakObjectPtr<class UInstancedStaticMeshComponent> Cubes;
    double Speed=0.,Spin=0.,Drift=0.,Size=0.,Spread=0.,Spacing=0.;
    int32 Rows=0,Count=0;
    TArray<FTransform> Poses;
    TArray<FVector> Constants;
    bool Bind();
    void Evaluate(double Time);
};
