#pragma once

#include "CoreMinimal.h"
#include "PICO_MRTypes.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "JXPicoSceneSource.generated.h"

class UAndroidPermissionCallbackProxy;
class UBlueprintAsyncActionBase;
class UMRDelegateManagerPICO;

/** One measured obstacle in UE tracking axes. Dimensions are full sizes in meters. */
struct FJXPicoRoomSample
{
    FVector CenterMeters = FVector::ZeroVector;
    FQuat Rotation = FQuat::Identity;
    FVector SizeMeters = FVector::ZeroVector;
    bool bWall = false;
};

/** Provides PICO system Room Capture results to the game on the game thread. */
UCLASS()
class JXPICOSCENE_API UJXPicoSceneSource : public UGameInstanceSubsystem
{
    GENERATED_BODY()

public:
    void Update(bool bInHub, bool bTrackingValid, uint32 OriginRevision, bool bAllowRoomPrompts = true);
    bool RequestScan();
    uint64 GetSnapshotRevision() const { return SnapshotRevision; }
    const TArray<FJXPicoRoomSample>& GetSamples() const { return Samples; }
    FString GetStatusText() const { return StatusText; }
    virtual void Deinitialize() override;

private:
    enum class EOperation : uint8 { None, StartService, Query, Scan };

    void InvalidateSamples();
    void FinishAction();
    void RemovePermissionListener();
    void BeginService();
    void QueryScene();
    void LaunchScan();
    void PrepareMissingRoom();
    void RetryQuery(const TCHAR* ExhaustedMessage);
    void SetStatus(const TCHAR* Message);
    void OnPermissionResult(const TArray<FString>& Permissions, const TArray<bool>& Decisions);

    UFUNCTION()
    void OnServiceStarted(EResultPICO Result);

    UFUNCTION()
    void OnServiceFailed(EResultPICO Result);

    UFUNCTION()
    void OnSceneQueried(EResultPICO Result, const TArray<FMRSceneInfoPICO>& SceneInfos);

    UFUNCTION()
    void OnSceneQueryFailed(EResultPICO Result);

    UFUNCTION()
    void OnScanFinished(EResultPICO Result);

    UFUNCTION()
    void OnSceneDataUpdated();

    UPROPERTY(Transient)
    TObjectPtr<UBlueprintAsyncActionBase> ActiveAction;

    TWeakObjectPtr<UAndroidPermissionCallbackProxy> PermissionProxy;
    TWeakObjectPtr<UMRDelegateManagerPICO> SceneDelegates;
    FDelegateHandle PermissionDelegate;
    const void* ActiveSession = nullptr;
    EOperation Operation = EOperation::None;
    TArray<FJXPicoRoomSample> Samples;
    FString StatusText;
    uint64 SnapshotRevision = 0;
    uint32 CurrentOriginRevision = 0;
    uint32 QueryOriginRevision = 0;
    double NextOperationTime = 0.0;
    double OperationStartedAt = 0.0;
    int32 QueryRetries = 0;
    bool bHub = false;
    bool bAllowAutomaticRoomPrompts = true;
    bool bCanLocalize = false;
    bool bSceneExtensionsEnabled = false;
    bool bCapabilityChecked = false;
    bool bProviderUnsupported = false;
    bool bPermissionPrompted = false;
    bool bScanAttempted = false;
    bool bScanRequested = false;
    bool bQueryRequested = true;
};
