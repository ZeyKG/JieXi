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
    bool bLivePlane = false;
};

/** Finite foreground surface for the selector only. Axes are unit vectors in tracking space. */
struct FJXLensOccluder
{
    FVector CenterMeters = FVector::ZeroVector;
    FVector AxisU = FVector::RightVector;
    FVector AxisV = FVector::UpVector;
    double HalfWidthMeters = 0.;
    double HalfHeightMeters = 0.;
};

/** Provides PICO system Room Capture results to the game on the game thread. */
UCLASS()
class JXPICOSCENE_API UJXPicoSceneSource : public UGameInstanceSubsystem
{
    GENERATED_BODY()

public:
    void Update(bool bInHub, bool bTrackingValid, uint32 OriginRevision, bool bAllowRoomPrompts = true);
    bool RequestScan();
    bool RequestWallMesh();
    bool RequestRefresh();
    bool IsBusy() const;
    bool CanScan() const;
    uint64 GetSnapshotRevision() const { return SnapshotRevision; }
    const TArray<FJXPicoRoomSample>& GetSamples() const { return Samples; }
    const TArray<FJXLensOccluder>& GetLensOccluders() const { return LensOccluders; }
    FString GetStatusText() const { return StatusText; }
    virtual void Deinitialize() override;

private:
    enum class EOperation : uint8 { None, StartService, Query, Scan, StartPlanes, QueryPlanes, StartMesh, QueryMesh };

    // PICO may dispatch query completion while OpenXR owns the frame write lock.
    // Keep the owned result until Update has refreshed session and tracking state.
    TUniqueFunction<void()> PendingQuery;
    void CommitScene(EResultPICO Result, const TArray<FMRSceneInfoPICO>& SceneInfos);
    void CommitPlanes(EResultPICO Result, const TArray<FSpatialPlaneInfoPICO>& Planes);
    void InvalidateSamples();
    void QueuePlanes(bool bForLensOnly = false);
    void ClearLensOccluders();
    void UpdateLensOccluders(const TArray<FSpatialPlaneInfoPICO>& Planes, const FTransform& Inverse,
        double Units, const FVector& EyeMeters);
    void PumpPlanes();
    void StopPlanes();
    void PumpMesh();
    void StopMesh();
    void CommitMesh(const TArray<FSpatialMeshInfoPICO>& Infos);

    UFUNCTION()
    void OnMeshStarted(EResultPICO Result);
    UFUNCTION()
    void OnMeshQueried(EResultPICO Result, const TArray<FSpatialMeshInfoPICO>& Infos);
    UFUNCTION()
    void OnMeshFailure(EResultPICO Result);
    UFUNCTION()
    void OnMeshChanged();

    TArray<FJXPicoRoomSample> PreviousMeshWalls;
    // Tracking-space hints are deliberately private, never room samples.
    TArray<FJXPicoRoomSample> BoundaryHints;
    TArray<FJXPicoRoomSample> PreviousEvidence;
    TArray<FBox> CaptureExclusions;
    bool bMeshSupported=false;
    bool bMeshRequested=false;
    bool bMeshOwned=false;
    int32 MeshAttempts=0;
    double MeshNotBefore=0.;
    double PlaneNotBefore=0.;
    bool CanCommitQuery() const;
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

    UFUNCTION()
    void OnPlaneDataUpdated();

    UFUNCTION()
    void OnPlanesStarted(EResultPICO Result);

    UFUNCTION()
    void OnPlaneFailure(EResultPICO Result);

    UFUNCTION()
    void OnPlanesQueried(EResultPICO Result, const TArray<FSpatialPlaneInfoPICO>& Planes);

    UPROPERTY(Transient)
    TObjectPtr<UBlueprintAsyncActionBase> ActiveAction;

    TWeakObjectPtr<UAndroidPermissionCallbackProxy> PermissionProxy;
    TWeakObjectPtr<UMRDelegateManagerPICO> SceneDelegates;
    FDelegateHandle PermissionDelegate;
    const void* ActiveSession = nullptr;
    EOperation Operation = EOperation::None;
    TArray<FJXPicoRoomSample> Samples;
    TArray<FJXLensOccluder> LensOccluders;
    TMap<FSpatialUUIDPICO, int64> FreshLensPlanes;
    bool bLensOnlyProbe = false;
    FString StatusText;
    uint64 SnapshotRevision = 0;
    uint32 CurrentOriginRevision = 0;
    uint32 QueryOriginRevision = 0;
    double NextOperationTime = 0.0;
    double OperationStartedAt = 0.0;
    int32 QueryRetries = 0;
    int32 PlaneAttempts = 0;
    bool bPlaneSupported = false;
    bool bPlanesRequested = false;
    bool bPlaneOwned = false;
    bool bForcePlanes = false;
    bool bHub = false;
    bool bAllowAutomaticRoomPrompts = true;
    bool bCanLocalize = false;
    bool bSceneExtensionsEnabled = false;
    bool bCaptureOwned = false;
    bool bReloadCapture = false;
    bool bCapabilityChecked = false;
    bool bProviderUnsupported = false;
    bool bPermissionPrompted = false;
    bool bScanAttempted = false;
    bool bScanRequested = false;
    bool bQueryRequested = true;
};
