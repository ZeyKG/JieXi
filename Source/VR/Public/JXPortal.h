#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "JXPrototypeWorld.h"
#include "JXPortal.generated.h"

class UBoxComponent;
class UStaticMeshComponent;
class UPointLightComponent;
class UTextRenderComponent;
class AJXRealityWorldManager;
class AJXDesktopCharacter;
class UJXPortalPreviewComponent;

UCLASS(Blueprintable)
class VR_API AJXPortal : public AActor
{
    GENERATED_BODY()
public:
    AJXPortal();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void OnConstruction(const FTransform& Transform) override;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="JX|Portal") TObjectPtr<UBoxComponent> Trigger;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="JX|Portal") TObjectPtr<UStaticMeshComponent> DoorVisual;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="JX|Portal") TObjectPtr<UPointLightComponent> Light;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="JX|Portal") TObjectPtr<UTextRenderComponent> Label;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="JX|Portal") TObjectPtr<UStaticMeshComponent> FrameLeft;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="JX|Portal") TObjectPtr<UStaticMeshComponent> FrameRight;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="JX|Portal") TObjectPtr<UStaticMeshComponent> FrameTop;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="JX|Portal") TObjectPtr<UJXPortalPreviewComponent> PortalPreview;
    /** Empty only in the legacy single-map prototype. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Portal") TSoftObjectPtr<UWorld> DestinationMap;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Portal") FVector Destination = FVector::ZeroVector;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Portal") FLinearColor PortalColor = FLinearColor::White;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Portal") FText PortalLabel;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Portal") TObjectPtr<UStaticMesh> PortalMesh;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Portal") TObjectPtr<UMaterialInterface> PortalMaterial;
    /** Turn off the blockout frame when a separate artist-authored frame is placed. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Portal") bool bShowDefaultFrame = true;
    /** When enabled, crossing this doorway changes the room in place rather than loading a map. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Reality") bool bRealityOverlayPortal = false;
    /** Optional surface for a designer-provided portal preview material. Off keeps the room visible through the frame. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Reality") bool bShowOverlaySurface = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Reality") EJXPrototypeArea OverlayTheme = EJXPrototypeArea::City;
    UPROPERTY(EditInstanceOnly, BlueprintReadWrite, Category="JX|Reality") TObjectPtr<AJXRealityWorldManager> RealityManager;
    /** Distance in cm from the doorway plane before a crossing is confirmed. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Reality", meta=(ClampMin="0.1")) float CrossingThreshold = 10.f;
    /** Keep the pawn's world-space location through a hard level load. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Aligned Travel") bool bPreservePositionOnTravel = false;
    /** Switch maps only after crossing the actual portal plane. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Aligned Travel") bool bRequirePlaneCrossingForTravel = false;
private:
    bool bTravelRequested = false;
    TWeakObjectPtr<AJXDesktopCharacter> CrossingPlayer;
    int32 PreviousSide = 0;
    void RefreshVisuals();
    void RequestMapTravel(AJXDesktopCharacter* Player);
    int32 GetSide(const AJXDesktopCharacter* Player) const;
    UFUNCTION() void OnEnter(UPrimitiveComponent* Overlapped, AActor* Other, UPrimitiveComponent* OtherComp, int32 BodyIndex, bool bFromSweep, const FHitResult& Sweep);
    UFUNCTION() void OnExit(UPrimitiveComponent* Overlapped, AActor* Other, UPrimitiveComponent* OtherComp, int32 BodyIndex);
};
