#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "JXPortalCompositeExperiment.generated.h"

class UCameraComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UPrimitiveComponent;
class UTexture;

/** Experimental post-tonemap compositor. No activation unless explicitly called.
 * Desktop only until custom depth, color space, and stereo are verified per platform. */
UCLASS(ClassGroup=(JX), meta=(BlueprintSpawnableComponent))
class VR_API UJXPortalCompositeExperiment : public UActorComponent
{
    GENERATED_BODY()
public:
    /** Material must be the three-slot post-process asset created by the companion script.
     * Returns false without changing the camera if r.CustomDepth does not support stencil. */
    UFUNCTION(BlueprintCallable, Category="JX|Portal Composite Experiment")
    bool StartComposite(UCameraComponent* Camera, UMaterialInterface* PostProcessMaterial);

    /** Slots 0..2 require unique stencil IDs 1..255. Caller supplies the completed target RT. */
    UFUNCTION(BlueprintCallable, Category="JX|Portal Composite Experiment")
    bool BindPortal(int32 Slot, UPrimitiveComponent* PortalSurface, UTexture* ViewTexture, int32 StencilId);

    /** Only release a slot if it is still owned by this surface. */
    bool UnbindPortal(int32 Slot, UPrimitiveComponent* ExpectedSurface);
    bool IsActiveFor(const UCameraComponent* Camera, const UMaterialInterface* PostProcessMaterial) const;
    bool HasBoundPortals() const;

    UFUNCTION(BlueprintCallable, Category="JX|Portal Composite Experiment")
    void StopComposite();

    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
private:
    struct FPreviousSurface
    {
        TWeakObjectPtr<UPrimitiveComponent> Component;
        bool bRenderInMainPass = true;
        bool bRenderCustomDepth = false;
        int32 Stencil = 0;
        uint8 WriteMask = 0;
        int32 AllocatedStencil = 0;
    };
    FPreviousSurface Previous[3];
    UPROPERTY(Transient) TObjectPtr<UCameraComponent> TargetCamera;
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Material;
    UPROPERTY(Transient) TObjectPtr<UMaterialInterface> SourceMaterial;
    float PreviousBlendWeight = 1.f;
    bool bChangedBlendWeight = false;
    void ClearSlot(int32 Slot);
};
