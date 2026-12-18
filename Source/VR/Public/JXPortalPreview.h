#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "JXPortalPreview.generated.h"

class UMaterialInterface;
class UMaterialInstanceDynamic;
class USceneCaptureComponent2D;
class UTextureRenderTarget2D;
class APlayerCameraManager;
class APlayerController;
class UJXAuxiliaryPreviewComponent;
class UJXPortalCompositeExperiment;

/** Desktop world captures and portable XR door previews of authored destinations.
 * The desktop material samples PortalView using screen-space ViewportUV.
 * Captures cannot see a platform-composited passthrough camera. */
UCLASS(ClassGroup=(JX), meta=(BlueprintSpawnableComponent))
class VR_API UJXPortalPreviewComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UJXPortalPreviewComponent();
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

    /** Disabled by default. One runtime render target is created per enabled portal. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="JX|Portal Preview") bool bPreviewEnabled = false;
    /** Unlit two-sided material using PortalView and screen-space ViewportUV. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Portal Preview") TObjectPtr<UMaterialInterface> PreviewMaterial;
    /** Optional render target template. A transient copy is made for each doorway. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="JX|Portal Preview") TObjectPtr<UTextureRenderTarget2D> PreviewTargetTemplate;
    /** Linear color gain for the other world; neutral when returning through the active portal. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Portal Preview") FLinearColor PreviewTint = FLinearColor::White;
    /** Manual exposure compensation of the independent scene capture, in EV. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Portal Preview", meta=(ClampMin="-15", ClampMax="15", Units="EV")) float CaptureExposureBias = -4.f;
    /** Empirical compensation for the preview material's second exposure pass. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Portal Preview", meta=(ClampMin="0", ClampMax="64")) float PreviewExposureGain = 16.f;
    /** Optional approximation to counter the current world's tint on the door surface. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Portal Preview") FLinearColor PreviewMaterialTint = FLinearColor::White;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Portal Preview", meta=(ClampMin="128", ClampMax="2048")) int32 PreviewWidth = 512;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Portal Preview", meta=(ClampMin="0.016", ClampMax="1.0", Units="s")) float UpdateIntervalSeconds = 0.067f;
    /** Opt-in: use the viewport width, limited by MaximumPreviewWidth. More pixels cost GPU time and memory. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Portal Preview|Performance") bool bMatchViewportResolution = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Portal Preview|Performance", meta=(ClampMin="128", ClampMax="4096", UIMin="512", UIMax="2048", EditCondition="bMatchViewportResolution")) int32 MaximumPreviewWidth = 1920;
    /** Opt-in: update every game frame instead of using the legacy interval. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Portal Preview|Performance") bool bCaptureEveryFrameWhileVisible = false;
    /** Opt-in: skip captures when a conservative camera cone excludes the entire door bounding sphere. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Portal Preview|Performance") bool bSkipCaptureWhenOffscreen = false;
    /** Persist render history for temporal effects; increases memory and may produce ghosting. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Portal Preview|Performance") bool bPersistCaptureHistory = false;
    /** Extra angle avoids dropping captures at the screen edge. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Portal Preview|Performance", meta=(ClampMin="0", ClampMax="30", Units="deg", EditCondition="bSkipCaptureWhenOffscreen")) float VisibilityMarginDegrees = 5.f;
    /** Experimental: capture the actual destination map in a separate, session-cached
     * preview world. The map's static actors and lighting are used; gameplay does not
     * tick there. While loading or if unavailable, use the legacy proxy capture. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Portal Preview|Experimental") bool bUseAuxiliaryDestination = false;
    /** Composite the capture after the main camera tonemapper using custom
     * stencil. Experimental desktop path; requires r.CustomDepth=3 and the
     * matching three-slot material. Falls back to the normal portal surface. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Portal Preview|Experimental") bool bUsePostTonemapComposite = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Portal Preview|Experimental", meta=(EditCondition="bUsePostTonemapComposite")) TObjectPtr<UMaterialInterface> PostProcessMaterial;
    /** If set, capture only placed proxy actors with this tag. Proxies can be marked Visible in Scene Capture Only. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Portal Preview") FName ShowOnlyActorTag = NAME_None;

    /** Development counters: requests are CPU-side calls, not measurements of displayed GPU frames. */
    uint64 CaptureRequests = 0;
    uint64 EligibleTicks = 0;
    uint64 OffscreenTicks = 0;
    float LastCaptureIntervalSeconds = 0.f;
    int32 GetTargetWidth() const { return TargetWidth; }
    int32 GetTargetHeight() const { return TargetHeight; }

    /** Leave only the outline visible to show the current platform camera layer through the gate. */
    void SetXRApertureTransparent(bool bTransparent);

private:
    UPROPERTY(Transient) TObjectPtr<USceneCaptureComponent2D> Capture;
    UPROPERTY(Transient) TObjectPtr<UTextureRenderTarget2D> RenderTarget;
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> DynamicMaterial;
    UPROPERTY(Transient) TObjectPtr<UJXAuxiliaryPreviewComponent> AuxiliaryPreview;
    TWeakObjectPtr<UJXPortalCompositeExperiment> SharedComposite;
    int32 CompositeSlot = INDEX_NONE;
    bool bCompositeAttempted = false;
    bool bUsingAuxiliaryCapture = false;
    bool bReportedAuxiliaryFailure = false;
    bool bUsingBakedPreview = false;
    bool bUsingPanorama = false;
    FTransform LastPanoramaTransform;
    bool bXRApertureTransparent = false;
    float TimeUntilCapture = 0.f;
    int32 TargetWidth = 0;
    int32 TargetHeight = 0;
    double LastCaptureTimeSeconds = -1.0;
    bool CreatePreview();
    bool ApplyBakedPreview();
    bool ApplyFocus3Panorama();
    void UpdatePanoramaTransform();
    void UpdateSize(int32 ViewWidth, int32 ViewHeight);
    bool IsConservativelyVisible(const APlayerCameraManager* Camera, int32 ViewWidth, int32 ViewHeight) const;
    void TryBindComposite(APlayerController* Controller);
    void ReleaseComposite();
};
