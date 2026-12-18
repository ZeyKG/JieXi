#include "JXPicoSceneSource.h"

#include "AndroidPermissionCallbackProxy.h"
#include "AndroidPermissionFunctionLibrary.h"
#include "Engine/Engine.h"
#include "HAL/PlatformTime.h"
#include "IOpenXRHMD.h"
#include "IXRTrackingSystem.h"
#include "Modules/ModuleManager.h"
#include "OpenXRCore.h"
#include "PICO_MRAsyncActions.h"
#include "PICO_MRFunctionLibrary.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, JXPicoScene)

DEFINE_LOG_CATEGORY_STATIC(LogJXPicoScene, Log, All);

namespace
{
const TCHAR* SpatialPermission = TEXT("com.picovr.permission.SPATIAL_DATA");
constexpr int32 MaximumRetries = 2;
constexpr double RetryDelaySeconds = 1.5;
constexpr double QueryTimeoutSeconds = 15.0;
constexpr double ScanTimeoutSeconds = 300.0;

const TArray<ESemanticLabelPICO> ObstacleLabels = {
    ESemanticLabelPICO::Wall, ESemanticLabelPICO::Table, ESemanticLabelPICO::Sofa,
    ESemanticLabelPICO::Chair, ESemanticLabelPICO::Cabinet, ESemanticLabelPICO::Bed,
    ESemanticLabelPICO::Plant, ESemanticLabelPICO::Screen, ESemanticLabelPICO::Refrigerator,
    ESemanticLabelPICO::Washing_Machine, ESemanticLabelPICO::Air_Conditioner,
    ESemanticLabelPICO::Lamp, ESemanticLabelPICO::Stairway
};

IXRTrackingSystem* GetTrackingSystem()
{
    return GEngine ? GEngine->XRSystem.Get() : nullptr;
}

IOpenXRHMD* GetOpenXRHMD()
{
    IXRTrackingSystem* Tracking = GetTrackingSystem();
    return Tracking ? Tracking->GetIOpenXRHMD() : nullptr;
}

bool MakeRoomSample(const FMRSceneInfoPICO& Scene, const FTransform& WorldToTracking, double WorldToMeters,
    FJXPicoRoomSample& Sample)
{
    if (!Scene.UUID.IsValid() || !ObstacleLabels.Contains(Scene.Semantic) ||
        Scene.ScenePose.ContainsNaN() || !Scene.ScenePose.GetRotation().IsNormalized() ||
        Scene.ScenePose.Equals(FTransform::Identity))
    {
        return false;
    }

    FTransform BoundsInEntity;
    Sample.bWall = Scene.Semantic == ESemanticLabelPICO::Wall;
    if (Sample.bWall)
    {
        FBoundingBox2DPICO Bounds;
        if (UMRFunctionLibraryPICO::GetSceneBoundingBox2DPICO(Scene.UUID, Bounds))
        {
            // The SDK's Center field is the rectangle's minimum corner in UE local axes.
            const FVector Size(0.0, Bounds.Extent.Width, Bounds.Extent.Height);
            BoundsInEntity.SetLocation(Bounds.Center + Size * 0.5);
            Sample.SizeMeters = FVector(Size.Y, 0.0, Size.Z) / WorldToMeters;
        }
        else
        {
            TArray<FVector> Vertices;
            if (!UMRFunctionLibraryPICO::GetSceneBoundingPolygonPICO(Scene.UUID, Vertices) || Vertices.Num() < 3)
                return false;
            FBox WallBounds(ForceInit);
            for (const FVector& Vertex : Vertices)
            {
                if (Vertex.ContainsNaN()) return false;
                WallBounds += Vertex;
            }
            const FVector Size = WallBounds.GetSize();
            BoundsInEntity.SetLocation(WallBounds.GetCenter());
            Sample.SizeMeters = FVector(Size.Y, 0.0, Size.Z) / WorldToMeters;
        }

        BoundsInEntity.SetRotation(FQuat(FVector::UpVector, UE_DOUBLE_HALF_PI));
    }
    else
    {
        FBoundingBox3DPICO Bounds;
        if (!UMRFunctionLibraryPICO::GetSceneBoundingBox3DPICO(Scene.UUID, Bounds))
        {
            return false;
        }

        // The 3D getter scales the raw XR-local pose to UE units but keeps its axes.
        const FVector Origin = Bounds.Center.GetLocation();
        const FQuat Rotation = Bounds.Center.GetRotation();
        if (Bounds.Center.ContainsNaN() || !Rotation.IsNormalized()) return false;
        BoundsInEntity = FTransform(FQuat(-Rotation.Z, Rotation.X, Rotation.Y, -Rotation.W),
            FVector(-Origin.Z, Origin.X, Origin.Y));
        Sample.SizeMeters = FVector(Bounds.Extent.Depth, Bounds.Extent.Width, Bounds.Extent.Height) / WorldToMeters;
    }

    const FTransform BoundsInTracking = BoundsInEntity * Scene.ScenePose * WorldToTracking;
    Sample.CenterMeters = BoundsInTracking.GetLocation() / WorldToMeters;
    Sample.Rotation = BoundsInTracking.GetRotation().GetNormalized();
    return !BoundsInTracking.ContainsNaN() && !Sample.SizeMeters.ContainsNaN() &&
        Sample.Rotation.IsNormalized() && Sample.SizeMeters.GetMax() <= 30.0 &&
        Sample.SizeMeters.X >= 0.03 && Sample.SizeMeters.Z >= 0.03 &&
        (Sample.bWall || Sample.SizeMeters.Y >= 0.03);
}
}

void UJXPicoSceneSource::Update(bool bInHub, bool bTrackingValid, uint32 OriginRevision, bool bAllowRoomPrompts)
{
    bHub = bInHub;
    bAllowAutomaticRoomPrompts = bAllowRoomPrompts;
    bCanLocalize = bTrackingValid;
    IOpenXRHMD* HMD = GetOpenXRHMD();
    const void* Session = HMD ? HMD->GetSession() : nullptr;
    if (ActiveSession != Session)
    {
        FinishAction();
        InvalidateSamples();
        ActiveSession = Session;
        bQueryRequested = true;
        bSceneExtensionsEnabled = Session && HMD->IsExtensionEnabled(TEXT("XR_PICO_scene_capture")) &&
            HMD->IsExtensionEnabled(TEXT("XR_PICO_spatial_sensing"));
        bCapabilityChecked = false;
        bProviderUnsupported = false;
        QueryRetries = 0;
        NextOperationTime = FPlatformTime::Seconds() + RetryDelaySeconds;
        if (Session && !bSceneExtensionsEnabled)
        {
            UE_LOG(LogJXPicoScene, Warning, TEXT("PICO Room Capture extensions were not enabled by the OpenXR runtime"));
        }
    }
    if (CurrentOriginRevision != OriginRevision)
    {
        CurrentOriginRevision = OriginRevision;
        InvalidateSamples();
        bQueryRequested = true;
        QueryRetries = 0;
    }
    if (!bSceneExtensionsEnabled)
    {
        if (!PermissionDelegate.IsValid())
            SetStatus(Session ? TEXT("ROOM CAPTURE IS UNAVAILABLE ON THIS RUNTIME.") : TEXT(""));
        return;
    }
    if (!bHub || !bCanLocalize || !HMD->IsFocused()) return;
    if (!bCapabilityChecked)
    {
        XrSystemSceneCapturePropertiesPICO SceneProperties = {XR_TYPE_SYSTEM_SCENE_CAPTURE_PROPERTIES_PICO};
        XrSystemProperties Properties = {XR_TYPE_SYSTEM_PROPERTIES, &SceneProperties};
        const XrResult Result = xrGetSystemProperties(HMD->GetInstance(), HMD->GetSystem(), &Properties);
        bCapabilityChecked = true;
        bProviderUnsupported = XR_FAILED(Result) || SceneProperties.supportsSceneCapture != XR_TRUE;
        UE_LOG(LogJXPicoScene, Display, TEXT("PICO Room Capture capability result=%d supported=%d"),
            static_cast<int32>(Result), !bProviderUnsupported);
        if (bProviderUnsupported) SetStatus(TEXT("ROOM CAPTURE IS UNAVAILABLE ON THIS DEVICE."));
    }
    if (bProviderUnsupported) return;
    if (!SceneDelegates.IsValid())
    {
        UMRDelegateManagerPICO* Manager = UMRFunctionLibraryPICO::GetMRDelegateManagerPICO();
        Manager->SceneCaptureDataUpdatedDelegate.AddUniqueDynamic(this, &UJXPicoSceneSource::OnSceneDataUpdated);
        SceneDelegates = Manager;
    }

    const double Now = FPlatformTime::Seconds();
    if (Operation == EOperation::Scan)
    {
        if (Now - OperationStartedAt > ScanTimeoutSeconds)
        {
            FinishAction();
            OnSceneDataUpdated();
            SetStatus(TEXT("CHECKING FOR A SAVED ROOM SCAN."));
        }
        return;
    }
    if (Operation == EOperation::StartService || Operation == EOperation::Query)
    {
        if (Now - OperationStartedAt <= QueryTimeoutSeconds) return;
        FinishAction();
        RetryQuery(TEXT("ROOM DATA TIMED OUT. REQUEST A NEW SCAN."));
        return;
    }
    if (Operation != EOperation::None || PermissionDelegate.IsValid() || Now < NextOperationTime ||
        (!bQueryRequested && !bScanRequested))
    {
        return;
    }

    if (!UAndroidPermissionFunctionLibrary::CheckPermission(SpatialPermission))
    {
        InvalidateSamples();
        if (!bAllowAutomaticRoomPrompts && !bScanRequested)
        {
            NextOperationTime = Now + RetryDelaySeconds;
            return;
        }
        if (bPermissionPrompted) return;
        bPermissionPrompted = true;
        SetStatus(TEXT("ALLOW SPATIAL DATA SO THE GAME CAN READ YOUR ROOM."));
        UAndroidPermissionCallbackProxy* Proxy = UAndroidPermissionFunctionLibrary::AcquirePermissions({SpatialPermission});
        if (Proxy)
        {
            PermissionProxy = Proxy;
            PermissionDelegate = Proxy->OnPermissionsGrantedDelegate.AddUObject(this, &UJXPicoSceneSource::OnPermissionResult);
        }
        else
        {
            bQueryRequested = false;
            bScanRequested = false;
            SetStatus(TEXT("SPATIAL DATA PERMISSION IS UNAVAILABLE."));
        }
        return;
    }

    if (UMRFunctionLibraryPICO::GetSceneCaptureServiceStatePICO() != EMRStatePICO::Running)
    {
        BeginService();
    }
    else if (bScanRequested)
    {
        LaunchScan();
    }
    else
    {
        QueryScene();
    }
}

bool UJXPicoSceneSource::RequestScan()
{
    if (!bHub || !bSceneExtensionsEnabled || bProviderUnsupported) return false;
    if (Operation == EOperation::Scan || bScanRequested) return true;
    bPermissionPrompted = false;
    bScanRequested = true;
    QueryRetries = 0;
    NextOperationTime = 0.0;
    return true;
}

void UJXPicoSceneSource::BeginService()
{
    ULaunchSceneCaptureServicePICO_AsyncAction* Action = ULaunchSceneCaptureServicePICO_AsyncAction::LaunchSceneCaptureServicePICO_Async();
    ActiveAction = Action;
    Operation = EOperation::StartService;
    OperationStartedAt = FPlatformTime::Seconds();
    Action->OnSuccess.AddDynamic(this, &UJXPicoSceneSource::OnServiceStarted);
    Action->OnFailure.AddDynamic(this, &UJXPicoSceneSource::OnServiceFailed);
    SetStatus(TEXT("CONNECTING TO PICO ROOM CAPTURE."));
    Action->Activate();
}

void UJXPicoSceneSource::QueryScene()
{
    FSceneLoadInfoPICO LoadInfo;
    LoadInfo.SemanticFilter = ObstacleLabels;
    URequestSceneCapturesPICO_AsyncAction* Action = URequestSceneCapturesPICO_AsyncAction::RequestSceneCapturesPICO_Async(LoadInfo);
    ActiveAction = Action;
    Operation = EOperation::Query;
    OperationStartedAt = FPlatformTime::Seconds();
    QueryOriginRevision = CurrentOriginRevision;
    bQueryRequested = false;
    Action->OnSuccess.AddDynamic(this, &UJXPicoSceneSource::OnSceneQueried);
    Action->OnFailure.AddDynamic(this, &UJXPicoSceneSource::OnSceneQueryFailed);
    SetStatus(TEXT("LOCATING SCANNED WALLS AND FURNITURE."));
    Action->Activate();
}

void UJXPicoSceneSource::LaunchScan()
{
    ULaunchSceneCaptureAppPICO_AsyncAction* Action = ULaunchSceneCaptureAppPICO_AsyncAction::LaunchSceneCaptureAppPICO_Async();
    ActiveAction = Action;
    Operation = EOperation::Scan;
    OperationStartedAt = FPlatformTime::Seconds();
    bScanRequested = false;
    bScanAttempted = true;
    bQueryRequested = false;
    InvalidateSamples();
    Action->OnSuccess.AddDynamic(this, &UJXPicoSceneSource::OnScanFinished);
    Action->OnFailure.AddDynamic(this, &UJXPicoSceneSource::OnScanFinished);
    SetStatus(TEXT("FOLLOW PICO ROOM CAPTURE TO SCAN THE ROOM."));
    Action->Activate();
}

void UJXPicoSceneSource::OnServiceStarted(EResultPICO Result)
{
    FinishAction();
    UE_LOG(LogJXPicoScene, Display, TEXT("PICO Room Capture service started result=%d"), static_cast<int32>(Result));
}

void UJXPicoSceneSource::OnServiceFailed(EResultPICO Result)
{
    FinishAction();
    UE_LOG(LogJXPicoScene, Warning, TEXT("PICO Room Capture service failed result=%d"), static_cast<int32>(Result));
    if (Result == EResultPICO::XR_Error_Permission_Insufficient_PICO)
    {
        bQueryRequested = false;
        bScanRequested = false;
        SetStatus(TEXT("PICO DID NOT GRANT SPATIAL DATA ACCESS."));
        return;
    }
    if (Result == EResultPICO::XR_Error_FeatureUnsupported || Result == EResultPICO::XR_Error_FunctionUnsupported)
    {
        bProviderUnsupported = true;
        bQueryRequested = false;
        bScanRequested = false;
        SetStatus(TEXT("ROOM CAPTURE IS UNAVAILABLE ON THIS DEVICE."));
        return;
    }
    RetryQuery(TEXT("PICO ROOM CAPTURE COULD NOT START. REQUEST A NEW SCAN."));
}

void UJXPicoSceneSource::OnSceneQueried(EResultPICO Result, const TArray<FMRSceneInfoPICO>& SceneInfos)
{
    FinishAction();
    IXRTrackingSystem* Tracking = GetTrackingSystem();
    IOpenXRHMD* HMD = GetOpenXRHMD();
    if (!Tracking || !HMD || HMD->GetSession() != ActiveSession ||
        !bHub || !bCanLocalize || QueryOriginRevision != CurrentOriginRevision)
    {
        bQueryRequested = true;
        return;
    }

    const FTransform TrackingToWorld = Tracking->GetTrackingToWorldTransform();
    const double WorldToMeters = Tracking->GetWorldToMetersScale();
    if (TrackingToWorld.ContainsNaN() || !FMath::IsFinite(WorldToMeters) || WorldToMeters <= 0.0)
    {
        RetryQuery(TEXT("ROOM TRACKING IS UNAVAILABLE. REQUEST A NEW SCAN."));
        return;
    }

    TArray<FJXPicoRoomSample> NewSamples;
    TSet<FSpatialUUIDPICO> Seen;
    const FTransform WorldToTracking = TrackingToWorld.Inverse();
    for (const FMRSceneInfoPICO& Scene : SceneInfos)
    {
        FJXPicoRoomSample Sample;
        if (!Seen.Contains(Scene.UUID) && MakeRoomSample(Scene, WorldToTracking, WorldToMeters, Sample))
        {
            Seen.Add(Scene.UUID);
            NewSamples.Add(Sample);
        }
    }

    UE_LOG(LogJXPicoScene, Display, TEXT("PICO Room Capture query result=%d entities=%d obstacles=%d"),
        static_cast<int32>(Result), SceneInfos.Num(), NewSamples.Num());
    if (NewSamples.IsEmpty())
    {
        InvalidateSamples();
        if (SceneInfos.IsEmpty() && QueryRetries >= MaximumRetries) PrepareMissingRoom();
        else RetryQuery(TEXT("NO USABLE WALLS OR OBJECTS. REQUEST A NEW ROOM SCAN."));
        return;
    }

    Samples = MoveTemp(NewSamples);
    ++SnapshotRevision;
    QueryRetries = 0;
    SetStatus(TEXT(""));
}

void UJXPicoSceneSource::OnSceneQueryFailed(EResultPICO Result)
{
    FinishAction();
    UE_LOG(LogJXPicoScene, Warning, TEXT("PICO Room Capture query failed result=%d"), static_cast<int32>(Result));
    if (Result == EResultPICO::XR_Error_SpatialMapNotCreated_PICO ||
        Result == EResultPICO::XR_Error_AnchorEntityNotFound_PICO)
    {
        InvalidateSamples();
        PrepareMissingRoom();
        return;
    }
    if (Result == EResultPICO::XR_Error_Permission_Insufficient_PICO)
    {
        InvalidateSamples();
        SetStatus(TEXT("PICO DID NOT GRANT SPATIAL DATA ACCESS."));
        return;
    }
    RetryQuery(TEXT("COULD NOT LOCATE THE SAVED ROOM. REQUEST A NEW SCAN."));
}

void UJXPicoSceneSource::OnScanFinished(EResultPICO Result)
{
    FinishAction();
    UE_LOG(LogJXPicoScene, Display, TEXT("PICO Room Capture system scan completed result=%d"), static_cast<int32>(Result));
    if (Result == EResultPICO::XR_Success || Result == EResultPICO::XR_Scene_Capture_Process_Successful)
    {
        OnSceneDataUpdated();
        SetStatus(TEXT("LOADING THE NEW ROOM SCAN."));
        return;
    }
    SetStatus(TEXT("ROOM SCAN WAS NOT SAVED. REQUEST A NEW SCAN."));
}

void UJXPicoSceneSource::OnSceneDataUpdated()
{
    InvalidateSamples();
    bQueryRequested = true;
    QueryRetries = 0;
    NextOperationTime = FPlatformTime::Seconds() + RetryDelaySeconds;
}

void UJXPicoSceneSource::PrepareMissingRoom()
{
    if (bAllowAutomaticRoomPrompts && !bScanAttempted)
    {
        SetStatus(TEXT("NO SAVED ROOM. OPENING PICO ROOM CAPTURE."));
        bScanRequested = true;
        NextOperationTime = FPlatformTime::Seconds() + RetryDelaySeconds;
        return;
    }
    SetStatus(TEXT("NO SAVED ROOM. REQUEST A NEW ROOM SCAN."));
}

void UJXPicoSceneSource::RetryQuery(const TCHAR* ExhaustedMessage)
{
    if (QueryRetries < MaximumRetries)
    {
        ++QueryRetries;
        bQueryRequested = true;
        NextOperationTime = FPlatformTime::Seconds() + RetryDelaySeconds;
        return;
    }
    bQueryRequested = false;
    bScanRequested = false;
    SetStatus(ExhaustedMessage);
}

void UJXPicoSceneSource::OnPermissionResult(const TArray<FString>& Permissions, const TArray<bool>& Decisions)
{
    const int32 Index = Permissions.IndexOfByKey(FString(SpatialPermission));
    if (Index == INDEX_NONE) return;
    RemovePermissionListener();
    if (Decisions.IsValidIndex(Index) && Decisions[Index])
    {
        NextOperationTime = FPlatformTime::Seconds() + RetryDelaySeconds;
        SetStatus(TEXT("SPATIAL DATA ACCESS GRANTED."));
    }
    else
    {
        bQueryRequested = false;
        bScanRequested = false;
        InvalidateSamples();
        SetStatus(TEXT("SPATIAL DATA ACCESS DENIED. ENABLE IT TO SCAN THE ROOM."));
    }
}

void UJXPicoSceneSource::SetStatus(const TCHAR* Message)
{
    StatusText = Message;
}

void UJXPicoSceneSource::InvalidateSamples()
{
    if (!Samples.IsEmpty())
    {
        Samples.Reset();
        ++SnapshotRevision;
    }
}

void UJXPicoSceneSource::RemovePermissionListener()
{
    if (UAndroidPermissionCallbackProxy* Proxy = PermissionProxy.Get())
    {
        Proxy->OnPermissionsGrantedDelegate.Remove(PermissionDelegate);
    }
    PermissionProxy.Reset();
    PermissionDelegate.Reset();
}

void UJXPicoSceneSource::FinishAction()
{
    if (auto* Service = Cast<ULaunchSceneCaptureServicePICO_AsyncAction>(ActiveAction.Get()))
    {
        Service->OnSuccess.RemoveAll(this);
        Service->OnFailure.RemoveAll(this);
    }
    else if (auto* Query = Cast<URequestSceneCapturesPICO_AsyncAction>(ActiveAction.Get()))
    {
        Query->OnSuccess.RemoveAll(this);
        Query->OnFailure.RemoveAll(this);
    }
    else if (auto* Scan = Cast<ULaunchSceneCaptureAppPICO_AsyncAction>(ActiveAction.Get()))
    {
        Scan->OnSuccess.RemoveAll(this);
        Scan->OnFailure.RemoveAll(this);
    }
    if (ActiveAction) ActiveAction->SetReadyToDestroy();
    ActiveAction = nullptr;
    Operation = EOperation::None;
}

void UJXPicoSceneSource::Deinitialize()
{
    RemovePermissionListener();
    if (UMRDelegateManagerPICO* Manager = SceneDelegates.Get()) Manager->SceneCaptureDataUpdatedDelegate.RemoveAll(this);
    FinishAction();
    IOpenXRHMD* HMD = GetOpenXRHMD();
    if (HMD && bSceneExtensionsEnabled && ActiveSession && HMD->GetSession() == ActiveSession &&
        UMRFunctionLibraryPICO::GetSceneCaptureServiceStatePICO() == EMRStatePICO::Running)
    {
        EResultPICO Result = EResultPICO::XR_Error_Unknown_PICO;
        UMRFunctionLibraryPICO::CloseSceneCaptureServicePICO(Result);
    }
    Super::Deinitialize();
}
