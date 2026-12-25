#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "JXRhythmLayout.generated.h"

class UMaterialInterface;
class USoundBase;
class UStaticMesh;
class UStaticMeshComponent;
class UTextRenderComponent;

/** One selectable world's authored settings. Zero timing overrides use the world chart. */
USTRUCT(BlueprintType)
struct VR_API FJXRhythmWorldSlot
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="World") TSoftObjectPtr<UWorld> Destination;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="World") FText DisplayName;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="World") FName BossActorName = TEXT("BP_JX_RealityEmitter_C_0");
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="World") FLinearColor PortalColor = FLinearColor::White;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Music") TSoftObjectPtr<USoundBase> Track;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Music", meta=(ClampMin="0", ClampMax="240"))
    float BPM = 0.f;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Music", meta=(Units="s", ClampMin="0"))
    float FirstBeatSeconds = 0.f;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Music", meta=(Units="s", ClampMin="0", ClampMax=".35"))
    float StrikeEarlySeconds = 0.f;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Music", meta=(Units="s", ClampMin="0", ClampMax=".35"))
    float StrikeLateSeconds = 0.f;
};

/** Editable player-relative door placement and level settings in the persistent map. */
UCLASS(BlueprintType, Blueprintable)
class VR_API AJXRhythmLayout : public AActor
{
    GENERATED_BODY()

public:
    AJXRhythmLayout();

    virtual void OnConstruction(const FTransform& Transform) override;
    virtual void PostRegisterAllComponents() override;

    /** Battle anchors are relative to this nominal height above the floor. */
    static constexpr double BattleDoorReferenceHeightCm = 170.;

    /** Default player-relative anchor indexed left, center, right. */
    static FTransform GetDefaultDoorTransform(int32 Slot, bool bBattle);

    UFUNCTION(BlueprintPure, Category="Rhythm Layout")
    FTransform GetSelectionDoorTransform(int32 Index) const;

    UFUNCTION(BlueprintPure, Category="Rhythm Layout")
    FTransform GetBattleDoorTransform(int32 Side) const;

    const FJXRhythmWorldSlot* GetWorldSlot(int32 Index) const;

    UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Rhythm Layout|Worlds") FJXRhythmWorldSlot Grove;
    UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Rhythm Layout|Worlds") FJXRhythmWorldSlot City;
    UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Rhythm Layout|Worlds") FJXRhythmWorldSlot Astral;

    UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Rhythm Layout|Comfort", meta=(Units="s", ClampMin=".2", ClampMax="1.5"))
    float DwellSeconds = .36f;
    UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Rhythm Layout|Comfort", meta=(Units="cm", ClampMin="35", ClampMax="70"))
    float ForwardReachCm = 55.f;
    UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Rhythm Layout|Comfort", meta=(Units="cm", ClampMin="25", ClampMax="60"))
    float StrikeHeightBelowEyeCm = 40.f;
    UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Rhythm Layout|Comfort", meta=(Units="ms", ClampMin="-180", ClampMax="180"))
    float TimingOffsetMs = 0.f;
    /** Incoming speed relative to the previous authored timing. The arrival beat stays fixed. */
    UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Rhythm Layout|Timing", meta=(ClampMin="1", ClampMax="1.7"))
    float InboundSpeedMultiplier = 1.25f;
    /** Remote capture orbit on each side of the centre view. The room-side anchors are independent. */
    UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Rhythm Layout|Presentation", meta=(Units="deg", ClampMin="32", ClampMax="50"))
    float RemoteSideViewDegrees = 46.f;

    UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Rhythm Layout|Presentation", meta=(ClampMin="0.5", ClampMax="1.5"))
    float GateHighlightStrength = 1.f;
    UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Rhythm Layout|Presentation", meta=(ClampMin="0", ClampMax="1"))
    float GateCueVolume = .38f;
    UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Rhythm Layout|Presentation", meta=(Units="s", ClampMin="0.12", ClampMax="0.45"))
    float ReturnTrailSeconds = .26f;
    UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Rhythm Layout|Presentation", meta=(ClampMin="0", ClampMax="1.5"))
    float BossResponseStrength = 1.f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Rhythm Layout|Doors") TObjectPtr<USceneComponent> GroveSelectionDoor;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Rhythm Layout|Doors") TObjectPtr<USceneComponent> CitySelectionDoor;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Rhythm Layout|Doors") TObjectPtr<USceneComponent> AstralSelectionDoor;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Rhythm Layout|Doors") TObjectPtr<USceneComponent> LeftBattleDoor;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Rhythm Layout|Doors") TObjectPtr<USceneComponent> CenterBattleDoor;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Rhythm Layout|Doors") TObjectPtr<USceneComponent> RightBattleDoor;

#if WITH_EDITORONLY_DATA
    /** Switch the guides between the selection and battle anchors. */
    UPROPERTY(EditInstanceOnly, Category="Rhythm Layout|Editor Preview") bool bPreviewBattleDoors = false;

private:
    UPROPERTY() TObjectPtr<UStaticMesh> GuidePlane;
    UPROPERTY() TObjectPtr<UMaterialInterface> GuideAperture;
    UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> DoorGuides;
    UPROPERTY() TArray<TObjectPtr<UTextRenderComponent>> DoorLabels;
#if WITH_EDITOR
    void RefreshEditorGuides();
#endif
#endif

private:
    UPROPERTY() TObjectPtr<USceneComponent> BattleEyeReference;
    /** The package records the completed migration on the next ordinary editor save. */
    UPROPERTY() bool bCardinalBattleAnchors = false;
    UPROPERTY() bool bFloorAlignedBattleAnchors = false;
    void MigrateBattleDoorAnchors();
};
