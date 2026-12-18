#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "JXAstralEyeSky.generated.h"

class UMaterialInterface;
class UMaterialInstanceDynamic;
class UStaticMeshComponent;
class UJXFractureRoom;

/** Animated sky in the streamed Astral level. The concert supplies the audible song position. */
UCLASS()
class VR_API AJXAstralEyeSky : public AActor
{
    GENERATED_BODY()

public:
    AJXAstralEyeSky();
    virtual void OnConstruction(const FTransform& Transform) override;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Astral Sky")
    TObjectPtr<UStaticMeshComponent> SkyMesh;

    UPROPERTY(EditAnywhere, Category="Astral Sky")
    TObjectPtr<UMaterialInterface> SkyMaterial;

    /** Lit wall counterpart of the sky ribbons, assigned on the streamed level instance. */
    UPROPERTY(EditInstanceOnly, Category="Astral Sky")
    TObjectPtr<UMaterialInterface> CanopyWallMaterial;

    /** Music time for the scene reveal and the end of the eye phase. */
    UPROPERTY(EditAnywhere, Category="Astral Sky", meta=(ClampMin="0", Units="s", DisplayName="Scene Transition Time"))
    float FadeStartSeconds = 60.f;

    /** Time for the scenery to reach its placed poses before the boss jumps. */
    UPROPERTY(EditAnywhere, Category="Astral Sky", meta=(ClampMin="0", Units="s", DisplayName="Scene Reveal Duration"))
    float FadeDurationSeconds = 8.f;

    void StartRound(const FVector& EyePosition, float InitialYaw, UJXFractureRoom* Room);
    void SetSongTime(double Seconds);
    void HideForRound();
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> SkyInstance;
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> WallInstance;
    TWeakObjectPtr<UJXFractureRoom> ProjectedRoom;
    TArray<TWeakObjectPtr<AActor>> SuppressedBackdrops;
};
