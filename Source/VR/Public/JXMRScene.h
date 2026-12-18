#pragma once

#include "CoreMinimal.h"

class AActor;
class APostProcessVolume;
class ULevel;
class USceneComponent;

/** Runtime presentation of one active level against the headset's camera layer. */
class VR_API FJXMRScene
{
public:
    void Update(ULevel* HubLevel);
    void Restore();

private:
    TWeakObjectPtr<ULevel> ConfiguredLevel;
    TArray<TWeakObjectPtr<AActor>> HiddenActors;
    TArray<TWeakObjectPtr<USceneComponent>> HiddenComponents;
    TArray<TWeakObjectPtr<APostProcessVolume>> DisabledPostProcess;
    void HideComponent(USceneComponent* Component);
};
