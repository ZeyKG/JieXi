#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#if PLATFORM_ANDROID
#include "RenderCommandFence.h"
#endif
#include "JXSeamlessWorld.generated.h"

class APlayerController;
class ACharacter;
class UJXAuxiliaryPreviewSubsystem;
class ULevelStreamingDynamic;
class ULevel;
class UWorld;

UENUM(BlueprintType)
enum class EJXSeamlessWorldState : uint8
{
    Prewarming,
    ActivatingInitial,
    Ready,
    Switching,
    Restoring,
    Failed
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FJXStreamSwitchFinished, FName, DestinationPackage, bool, bSucceeded);

/** Single-player manager for a persistent root map.
 * Android streams one authored level at a time. Desktop preloads the authored levels.
 * Exactly one world level is requested visible at a time after initialization.
 * Streamed actors receive EndPlay/BeginPlay on hide/show; this class does not
 * implement gameplay-state serialization or guarantee an atomic rendered frame. */
UCLASS(Blueprintable)
class VR_API AJXSeamlessWorld : public AActor
{
    GENERATED_BODY()
public:
    AJXSeamlessWorld();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    /** Four independently authored levels; index zero is the reality hub. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="JX|Seamless World")
    TArray<TSoftObjectPtr<UWorld>> WorldMaps;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Seamless World", meta=(ClampMin="1.0", Units="s"))
    float PrewarmTimeoutSeconds = 90.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="JX|Seamless World", meta=(ClampMin="0.5", Units="s"))
    float SwitchTimeoutSeconds = 10.f;

    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category="JX|Seamless World")
    EJXSeamlessWorldState State = EJXSeamlessWorldState::Prewarming;

    UPROPERTY(BlueprintAssignable, Category="JX|Seamless World")
    FJXStreamSwitchFinished OnSwitchFinished;

    /** A ready request switches visibility only. The existing persistent pawn is
     * not teleported, destroyed or replaced. Returns false when not accepted. */
    UFUNCTION(BlueprintCallable, Category="JX|Seamless World")
    bool RequestSwitch(APlayerController* Controller, TSoftObjectPtr<UWorld> Destination);

    UFUNCTION(BlueprintPure, Category="JX|Seamless World")
    bool IsReady() const { return State == EJXSeamlessWorldState::Ready; }

    /** True during initial prewarm/activation, switching and failure restoration. */
    UFUNCTION(BlueprintPure, Category="JX|Seamless World")
    bool IsSwitchInProgress() const
    {
        return State == EJXSeamlessWorldState::Prewarming || State == EJXSeamlessWorldState::ActivatingInitial ||
               State == EJXSeamlessWorldState::Switching || State == EJXSeamlessWorldState::Restoring;
    }

    UFUNCTION(BlueprintPure, Category="JX|Seamless World")
    TSoftObjectPtr<UWorld> GetActiveMap() const;
    ULevel* GetActiveVisibleLevel() const;

private:
    UPROPERTY(Transient) TArray<TObjectPtr<ULevelStreamingDynamic>> StreamedLevels;
    UPROPERTY(Transient) TArray<TObjectPtr<UWorld>> PreviewWorlds;
    UPROPERTY(Transient) TObjectPtr<UJXAuxiliaryPreviewSubsystem> PreviewSubsystem;
    UPROPERTY(Transient) TWeakObjectPtr<APlayerController> SwitchingController;
    int32 ActiveIndex = INDEX_NONE;
    int32 TargetIndex = INDEX_NONE;
    bool bUseIndependentPreviews = true;
    double StateElapsedSeconds = 0.0;
    FVector RequestLocation = FVector::ZeroVector;
    FRotator RequestRotation = FRotator::ZeroRotator;
    TWeakObjectPtr<ACharacter> InitiallyHeldCharacter;
    uint8 SavedMovementMode = 0;
    uint8 SavedCustomMovementMode = 0;
    FVector SavedVelocity = FVector::ZeroVector;

#if PLATFORM_ANDROID
    enum class EStreamCleanup : uint8
    {
        RequestCollection,
        WaitingForCollection,
        StartRenderFence,
        WaitingForRenderFence,
        WaitingForFrameCleanup
    };

    EStreamCleanup StreamCleanup = EStreamCleanup::RequestCollection;
    FDelegateHandle GarbageCollectCompleteHandle;
    FRenderCommandFence StreamCleanupFence;
    uint64 FirstSafeLoadFrame = 0;

    static bool IsUnloaded(const ULevelStreamingDynamic* Level);
    void OnGarbageCollectComplete();
    bool CanLoadAfterStreamCleanup();
#endif

    static FString PackageName(const TSoftObjectPtr<UWorld>& Map);
    int32 FindMapIndex(const TSoftObjectPtr<UWorld>& Map) const;
    void SetState(EJXSeamlessWorldState NewState);
    void BeginRollback(const TCHAR* Reason);
    void Fail(const TCHAR* Reason);
    bool IsLevelReady(int32 Index) const;
    void HoldInitialPlayer();
    void RestoreInitialPlayer();
};
