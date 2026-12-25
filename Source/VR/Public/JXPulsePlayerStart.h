#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "JXPulsePlayerStart.generated.h"

/** Aligns the third song's stage with the calibrated player room. */
UCLASS(meta=(DisplayName="自由选曲玩家出生点"))
class VR_API AJXPulsePlayerStart : public AActor
{
    GENERATED_BODY()
public:
    AJXPulsePlayerStart();

    /** Height of the editing handle above the floor. The capsule bottom marks the player's feet. */
    UPROPERTY(EditAnywhere, Category="Spawn", meta=(DisplayName="标记中心离地高度", ClampMin="0", Units="cm",
        ToolTip="胶囊底部是站立位置。箭头表示正前方。设为 0 可直接用标记坐标作为脚底位置。"))
    float HeightAboveFloor = 0.f;

    // Read the authored root before streaming has registered its components.
    FTransform GetAuthoredFloor() const;

#if WITH_EDITOR
    virtual void OnConstruction(const FTransform& Transform) override;
#endif
#if WITH_EDITORONLY_DATA
private:
    UPROPERTY()
    TObjectPtr<class UCapsuleComponent> StandingPreview;
#endif
};
