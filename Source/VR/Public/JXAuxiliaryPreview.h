#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "JXAuxiliaryPreview.generated.h"

class USceneCaptureComponent2D;
class UTextureRenderTarget2D;
class UWorld;
struct FJXAuxiliaryPreviewCache;

/** Session-owned cache. Each destination uses an independent GamePreview scene.
 * Worlds are retained until the GameInstance ends to avoid forced GC on every
 * portal traversal. They are static previews, not synchronized gameplay worlds. */
UCLASS()
class VR_API UJXAuxiliaryPreviewSubsystem : public UGameInstanceSubsystem
{
    GENERATED_BODY()
public:
    UJXAuxiliaryPreviewSubsystem();
    virtual ~UJXAuxiliaryPreviewSubsystem() override;
    virtual void Deinitialize() override;

    UWorld* AcquireWorld(const TSoftObjectPtr<UWorld>& Destination);
    bool PollWorld(UWorld* PreviewWorld, bool& bOutFailed);

private:
    TSharedPtr<FJXAuxiliaryPreviewCache> Cache;
};

/** Optional view into a real, separately rendered destination map.
 * BeginLoad is asynchronous; on readiness, callers configure the returned capture
 * transform, projection, post processing and call CaptureScene themselves.
 * Target actor BeginPlay and destination gameplay do not run in this preview.
 * Current preview worlds remain resident until the GameInstance shuts down. */
UCLASS(ClassGroup=(JX), meta=(BlueprintSpawnableComponent))
class VR_API UJXAuxiliaryPreviewComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UJXAuxiliaryPreviewComponent();
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    /** Call on the game thread after RegisterComponent. Returns false immediately
     * if prerequisites are missing; a true return means loading was requested. */
    bool BeginLoad(const TSoftObjectPtr<UWorld>& Destination, UTextureRenderTarget2D* InTarget);
    bool IsReady() const;
    bool HasFailed() const { return bFailed; }
    USceneCaptureComponent2D* GetCapture() const { return Capture; }
    UWorld* GetPreviewWorld() const { return PreviewWorld; }
    void Shutdown();

private:
    bool CreateCapture();
    UPROPERTY(Transient) TObjectPtr<UJXAuxiliaryPreviewSubsystem> Manager;
    UPROPERTY(Transient) TObjectPtr<UWorld> PreviewWorld;
    UPROPERTY(Transient) TObjectPtr<UTextureRenderTarget2D> Target;
    UPROPERTY(Transient) TObjectPtr<AActor> CaptureOwner;
    UPROPERTY(Transient) TObjectPtr<USceneCaptureComponent2D> Capture;
    bool bFailed = false;
};
