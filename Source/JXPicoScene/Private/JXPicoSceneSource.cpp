#include "JXPicoSceneSource.h"
#include "JXWallBox.h"
#include "JXWallMesh.h"

#include "AndroidPermissionCallbackProxy.h"
#include "AndroidPermissionFunctionLibrary.h"
#include "Engine/Engine.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IOpenXRHMD.h"
#include "IXRTrackingSystem.h"
#include "Modules/ModuleManager.h"
#include "OpenXRCore.h"
#include "PICO_MRAsyncActions.h"
#include "PICO_MRFunctionLibrary.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, JXPicoScene)

DEFINE_LOG_CATEGORY_STATIC(LogJXPicoScene, Log, All);

// AndroidPermission uses one process-wide proxy. Serialize this game's two
// requests on the game thread, independently of OpenXR session recreation.
namespace JXTrialPermissions
{
static bool IsTrial()
{
#if PLATFORM_ANDROID
    static const bool bTrial=FPlatformProcess::GetGameBundleId()==TEXT("com.betweenworlds.jiexi.trial");
    return bTrial;
#else
    return false;
#endif
}
static FDelegateHandle CameraRequest;
static double NextPrompt=0.;
static bool bAskedForCamera=false;

bool AwaitLensPermission(const UJXPicoSceneSource* Source)
{
    if (!Source || !IsTrial()) return false;
    if (CameraRequest.IsValid()) return true;
    if (bAskedForCamera) return false;
    if (Source->IsBusy() || FPlatformTime::Seconds()<NextPrompt) return true;
    auto* Proxy=UAndroidPermissionCallbackProxy::GetInstance();
    if (!Proxy) return false;
    bAskedForCamera=true;
    CameraRequest=Proxy->OnPermissionsGrantedDelegate.AddLambda([](const TArray<FString>& Names,const TArray<bool>& Answers)
    {
        const int32 Index=Names.IndexOfByKey(FString(TEXT("android.permission.CAMERA")));
        if (Index==INDEX_NONE && !Names.IsEmpty()) return;
        UAndroidPermissionCallbackProxy::GetInstance()->OnPermissionsGrantedDelegate.Remove(CameraRequest);
        CameraRequest.Reset();
        NextPrompt=FPlatformTime::Seconds()+.75;
        UE_LOG(LogJXPicoScene,Display,TEXT("JX_LENS camera permission granted=%d"),Answers.IsValidIndex(Index) && Answers[Index]);
    });
    UE_LOG(LogJXPicoScene,Display,TEXT("JX_LENS requesting camera permission"));
    if (!UAndroidPermissionFunctionLibrary::AcquirePermissions({TEXT("android.permission.CAMERA")}))
    {
        Proxy->OnPermissionsGrantedDelegate.Remove(CameraRequest);
        CameraRequest.Reset();
        return false;
    }
    return true;
}
}

namespace
{
const TCHAR* SpatialPermission = TEXT("com.picovr.permission.SPATIAL_DATA");
constexpr int32 MaximumRetries = 2;
constexpr int32 MaximumPlaneQueries = 3;
constexpr double PlaneDelaySeconds = 1.8;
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

// Real screens can arrive as an unlabelled vertical patch for the first few
// updates. Keep these small surfaces out of the round's wall/obstacle data.
bool LensSurface(const FSpatialPlaneInfoPICO& Plane, const FTransform& Inverse, double Units,
    FJXLensOccluder& Out)
{
    const bool Screen = Plane.Semantic == ESemanticLabelPICO::Screen;
    const bool Table = Plane.Semantic == ESemanticLabelPICO::Table;
    const bool Unknown = Plane.Semantic == ESemanticLabelPICO::Unknown;
    const bool Vertical = Plane.PlaneOrientation == EPlaneOrientationPICO::Vertical;
    const bool Upward = Plane.PlaneOrientation == EPlaneOrientationPICO::HorizontalUpward;
    if ((!Vertical || !(Screen || Unknown)) && (!Upward || !(Table || Unknown))) return false;
    if (!Plane.PlanePose.IsValid() || Plane.PlanePose.Equals(FTransform::Identity)) return false;

    const FTransform Local = Plane.PlanePose * Inverse;
    if (!Local.IsValid()) return false;
    const double NormalZ = FMath::Abs(Local.GetUnitAxis(EAxis::X).Z);
    if (Vertical ? NormalZ > .5 : NormalZ < .9) return false;

    // PICO returns entity-local UE units, with either dimension along
    // the Y axis. The SDK may rotate the basis by 90 degrees between queries.
    FBox Bounds(ForceInit);
    for (const FVector& V : Plane.Vertices)
    {
        if (V.ContainsNaN()) return false;
        Bounds += V;
    }
    if (Plane.Vertices.Num() < 3 || Bounds.GetSize().Y < .05 * Units || Bounds.GetSize().Z < .05 * Units)
    {
        const auto& Box = Plane.BoundingBox;
        if (Box.Center.ContainsNaN() || !(Box.Extent.Width > 0.f && Box.Extent.Height > 0.f)) return false;
        const FVector Half(0., .5 * Box.Extent.Width, .5 * Box.Extent.Height);
        Bounds = FBox(Box.Center - Half, Box.Center + Half);
    }
    const FVector Size = Bounds.GetSize() * Local.GetScale3D().GetAbs() / Units;
    if (Size.ContainsNaN() || Size.X > .06) return false;
    const double Long = FMath::Max(Size.Y, Size.Z);
    const double Short = FMath::Min(Size.Y, Size.Z);
    if (Short < .10 || Long < .22 || Long > 3. || Short > 1.6) return false;
    Out.CenterMeters = Local.TransformPosition(Bounds.GetCenter()) / Units;
    if (Out.CenterMeters.ContainsNaN()) return false;
    if (Unknown)
    {
        if (Vertical)
        {
            if (Long < .30 || Long > 1.2 || Short < .16 || Short > .75 ||
                Long / Short < 1.15 || Long / Short > 2.8) return false;
        }
        else if (Long < .40 || Long > 2. || Short < .22 || Short > 1.1 ||
            Out.CenterMeters.Z < .38 || Out.CenterMeters.Z > 1.3) return false;
    }
    Out.AxisU = Local.GetUnitAxis(EAxis::Y);
    Out.AxisV = Local.GetUnitAxis(EAxis::Z);
    Out.HalfWidthMeters = .5 * Size.Y;
    Out.HalfHeightMeters = .5 * Size.Z;
    return true;
}

// SDK 2D bounds are entity-local YZ, already scaled to UE units. Project
// actual corners onto gravity and a horizontal tangent instead of assuming
// that the device always reports a landscape rectangle with local Z up.
bool UprightWall(const FTransform& Pose, const FTransform& WorldToTracking, double Units,
    TConstArrayView<FVector> Vertices, const FBoundingBox2DPICO* Box, bool bLive, FJXPicoRoomSample& Out,
    bool bHint=false)
{
    if (Pose.ContainsNaN() || !Pose.IsRotationNormalized() || Pose.Equals(FTransform::Identity))
    {
        UE_LOG(LogJXPicoScene, Display, TEXT("JX_ROOM reject=pose live=%d"), bLive);
        return false;
    }
    const FTransform Local = Pose * WorldToTracking;
    const FVector Normal = Local.GetUnitAxis(EAxis::X);
    if (Local.ContainsNaN() || FMath::Abs(Normal.Z) > .18)
    {
        UE_LOG(LogJXPicoScene, Display, TEXT("JX_ROOM reject=tilted live=%d normalZ=%.3f"), bLive, Normal.Z);
        return false;
    }
    const FVector Along = FVector::CrossProduct(FVector::UpVector, Normal).GetSafeNormal();
    const FQuat Upright = Along.Rotation().Quaternion();
    const auto Project = [&](TConstArrayView<FVector> Points)
    {
        if (Points.Num() < 3) return false;
        FBox Bounds(ForceInit);
        for (const FVector& Point : Points)
        {
            if (Point.ContainsNaN()) return false;
            Bounds += Upright.UnrotateVector(Local.TransformPosition(Point)) / Units;
        }
        const FVector Size = Bounds.GetSize();
        if (Size.ContainsNaN() || Size.X < .3 || Size.Z < .5 || Size.GetMax() > 30.) return false;
        Out.CenterMeters = Upright.RotateVector(Bounds.GetCenter());
        Out.SizeMeters = FVector(Size.X, 0., Size.Z);
        Out.Rotation = Upright;
        Out.bWall = !bHint;
        Out.bLivePlane = bLive;
        return !Out.CenterMeters.ContainsNaN();
    };
    const bool bPolygon = Project(Vertices);
    if (!bPolygon)
    {
        if (!Box || !(Box->Extent.Width > 0.f && Box->Extent.Height > 0.f))
        {
            UE_LOG(LogJXPicoScene, Display, TEXT("JX_ROOM reject=boundary live=%d points=%d"), bLive, Vertices.Num());
            return false;
        }
        // Same centre and full dimensions as PICO_SceneCapturesGenerator.
        const auto Corners = JXWallBox::Corners(Box->Center, Box->Extent.Width, Box->Extent.Height);
        UE_LOG(LogJXPicoScene, Display, TEXT("JX_ROOM box poseMeters=%s offsetMeters=%s up=%s"),
            *(Local.GetLocation()/Units).ToString(), *(Box->Center/Units).ToString(), *Local.GetUnitAxis(EAxis::Z).ToString());
        if (!Project(Corners))
        {
            UE_LOG(LogJXPicoScene, Display, TEXT("JX_ROOM reject=dimensions live=%d width=%.3f height=%.3f"),
                bLive, Box->Extent.Width / Units, Box->Extent.Height / Units);
            return false;
        }
    }
    if (bHint) return true;
    UE_LOG(LogJXPicoScene, Display, TEXT("JX_ROOM wall source=%s shape=%s centerMeters=%s width=%.3f height=%.3f tangentYaw=%.2f"),
        bLive ? TEXT("live") : TEXT("capture"), bPolygon ? TEXT("vertices") : TEXT("box"),
        *Out.CenterMeters.ToString(), Out.SizeMeters.X, Out.SizeMeters.Z, Out.Rotation.Rotator().Yaw);
    return true;
}

FBox SampleBox(const FJXPicoRoomSample& S)
{
    const FVector Half=.5*S.SizeMeters;
    return FBox(-Half,Half).TransformBy(FTransform(S.Rotation,S.CenterMeters));
}

struct FWallEvidence
{
    JXWallMesh::FBuilder Builder{true};
    int32 Fresh=0,Excluded=0;
    const TArray<FJXPicoRoomSample>& Hints;

    FWallEvidence(const TArray<FJXPicoRoomSample>& InHints,const TArray<FBox>& Blocks) : Hints(InHints)
    {
        for (const auto& B : Blocks) Builder.Exclude(B);
    }

    void Face(const FVector& A,const FVector& B,const FVector& C,ESemanticLabelPICO Label,ESpatialMeshStatePICO State)
    {
        if (Hints.IsEmpty() || A.ContainsNaN() || B.ContainsNaN() || C.ContainsNaN()) return;
        if (Label!=ESemanticLabelPICO::Unknown && Label!=ESemanticLabelPICO::Wall)
        {
            if (Label==ESemanticLabelPICO::Floor || Label==ESemanticLabelPICO::Ceiling ||
                Label==ESemanticLabelPICO::VirtualWall) return;
            FBox Block(ForceInit);
            Block+=A; Block+=B; Block+=C;
            Builder.Exclude(Block);
            ++Excluded;
            return;
        }
        // Stable is the plugin's cached vertex array, not a second scan.
        if (State!=ESpatialMeshStatePICO::Added && State!=ESpatialMeshStatePICO::Updated) return;
        Builder.Add(A,B,C);
        ++Fresh;
    }

    int32 Publish(TArray<FJXPicoRoomSample>& Previous,TArray<FJXPicoRoomSample>& Samples,const TCHAR* Kind)
    {
        if (Hints.IsEmpty()) return 0;
        TArray<FJXPicoRoomSample> Current;
        int32 Accepted=0;
        for (const auto& W : Builder.Resolve())
        {
            auto Matches=[&](const FJXPicoRoomSample& S,bool bRepeat)
            {
                return JXWallMesh::Corroborates(W,{S.CenterMeters,S.Rotation.GetAxisX(),S.SizeMeters.X,S.SizeMeters.Z},bRepeat);
            };
            if (!Hints.ContainsByPredicate([&](const auto& S){ return Matches(S,false); })) continue;
            Current.Add(FJXPicoRoomSample{W.Center,W.Along.Rotation().Quaternion(),FVector(W.Width,0.,W.Height),true,true});
            if (!Previous.ContainsByPredicate([&](const auto& S){ return Matches(S,true); }) ||
                Samples.ContainsByPredicate([&](const auto& S){ return S.bWall && Matches(S,true); })) continue;
            Samples.Add(Current.Last());
            ++Accepted;
            UE_LOG(LogJXPicoScene,Display,TEXT("JX_ROOM wall source=%s_verified centerMeters=%s width=%.3f height=%.3f tangentYaw=%.2f"),
                Kind,*W.Center.ToString(),W.Width,W.Height,W.Along.Rotation().Yaw);
        }
        UE_LOG(LogJXPicoScene,Display,TEXT("JX_ROOM evidence=%s hints=%d freshFaces=%d excludedFaces=%d vertical=%d candidates=%d matched=%d prior=%d added=%d"),
            Kind,Hints.Num(),Fresh,Excluded,Builder.Stats.ValidFaces,Builder.Stats.Candidates,Current.Num(),Previous.Num(),Accepted);
        Previous=MoveTemp(Current);
        return Accepted;
    }
};

bool MakeRoomSample(const FMRSceneInfoPICO& Scene, const FTransform& WorldToTracking, double WorldToMeters,
    FJXPicoRoomSample& Sample)
{
    if (!Scene.UUID.IsValid() || !ObstacleLabels.Contains(Scene.Semantic)) return false;
    if (Scene.Semantic == ESemanticLabelPICO::Wall)
    {
        TArray<FVector> Vertices;
        UMRFunctionLibraryPICO::GetSceneBoundingPolygonPICO(Scene.UUID, Vertices);
        FBoundingBox2DPICO Box;
        const bool bBox = UMRFunctionLibraryPICO::GetSceneBoundingBox2DPICO(Scene.UUID, Box);
        return UprightWall(Scene.ScenePose, WorldToTracking, WorldToMeters, Vertices, bBox ? &Box : nullptr, false, Sample);
    }

    // Preserve furniture for the separate obstacle preview, never mark it as a wall.
    FBoundingBox3DPICO Bounds;
    if (!UMRFunctionLibraryPICO::GetSceneBoundingBox3DPICO(Scene.UUID, Bounds) ||
        Scene.ScenePose.ContainsNaN() || !Scene.ScenePose.IsRotationNormalized() ||
        Scene.ScenePose.Equals(FTransform::Identity)) return false;
    const FVector Origin = Bounds.Center.GetLocation();
    const FQuat Rotation = Bounds.Center.GetRotation();
    if (Bounds.Center.ContainsNaN() || !Rotation.IsNormalized()) return false;
    const FTransform BoundsInEntity(FQuat(-Rotation.Z, Rotation.X, Rotation.Y, -Rotation.W), FVector(-Origin.Z, Origin.X, Origin.Y));
    Sample.SizeMeters = FVector(Bounds.Extent.Depth, Bounds.Extent.Width, Bounds.Extent.Height) / WorldToMeters;
    const FTransform BoundsInTracking = BoundsInEntity * Scene.ScenePose * WorldToTracking;
    Sample.CenterMeters = BoundsInTracking.GetLocation() / WorldToMeters;
    Sample.Rotation = BoundsInTracking.GetRotation().GetNormalized();
    return !BoundsInTracking.ContainsNaN() && !Sample.SizeMeters.ContainsNaN() &&
        Sample.Rotation.IsNormalized() && Sample.SizeMeters.GetMax() <= 30.0 && Sample.SizeMeters.GetMin() >= .03;
}
}

void UJXPicoSceneSource::Update(bool bInHub, bool bTrackingValid, uint32 OriginRevision, bool bAllowRoomPrompts)
{
    const bool bEnteredHub = bInHub && !bHub;
    if (!bInHub && bHub)
    {
        ClearLensOccluders();
        if (bPlanesRequested) bQueryRequested = true;
        if (Samples.RemoveAll([](const FJXPicoRoomSample& S) { return S.bLivePlane; }) > 0)
        {
            ++SnapshotRevision;
            bQueryRequested = true;
        }
    }
    bHub = bInHub;
    bAllowAutomaticRoomPrompts = bAllowRoomPrompts;
    IOpenXRHMD* HMD = GetOpenXRHMD();
    const void* Session = HMD ? HMD->GetSession() : nullptr;
    const bool bLocalized = bTrackingValid && Session && HMD->IsFocused();
    const double Now = FPlatformTime::Seconds();
    if (ActiveSession != Session)
    {
        // The old runtime owns its providers. Never stop a new session's provider.
        FinishAction();
        InvalidateSamples();
        // Android can recreate the XR session while the system dialog is up.
        if (!JXTrialPermissions::IsTrial()) RemovePermissionListener();
        ActiveSession = Session;
        const bool bSensing = Session && HMD->IsExtensionEnabled(TEXT("XR_PICO_spatial_sensing"));
        bSceneExtensionsEnabled = bSensing && HMD->IsExtensionEnabled(TEXT("XR_PICO_scene_capture"));
        bPlaneSupported = bSensing && HMD->IsExtensionEnabled(TEXT("XR_PICO_spatial_plane"));
        bCaptureOwned = bReloadCapture = false;
        bPlaneOwned = bPlanesRequested = bForcePlanes = false;
        bMeshSupported = bSensing && HMD->IsExtensionEnabled(TEXT("XR_PICO_spatial_mesh"));
        bMeshOwned = bMeshRequested = false;
        PreviousMeshWalls.Reset();
        bCapabilityChecked = false;
        bProviderUnsupported = !bSceneExtensionsEnabled;
        bQueryRequested = true;
        bScanRequested = false;
        QueryRetries = 0;
        NextOperationTime = Now + RetryDelaySeconds;
    }
    if (CurrentOriginRevision != OriginRevision || (bCanLocalize && !bLocalized))
    {
        CurrentOriginRevision = OriginRevision;
        InvalidateSamples();
        bQueryRequested = true;
        QueryRetries = 0;
        StopPlanes();
    }
    bCanLocalize = bLocalized;
    // Run only from the normal game tick. Reading the HMD pose from inside
    // the PICO completion delegate can recursively lock the OpenXR frame.
    if (PendingQuery)
    {
        auto Commit = MoveTemp(PendingQuery);
        Commit();
    }
    if (!bHub || !bCanLocalize)
    {
        StopPlanes();
        return;
    }
    if (!bCapabilityChecked)
    {
        bCapabilityChecked = true;
        if (bSceneExtensionsEnabled)
        {
            XrSystemSceneCapturePropertiesPICO SceneProperties = {XR_TYPE_SYSTEM_SCENE_CAPTURE_PROPERTIES_PICO};
            XrSystemProperties Properties = {XR_TYPE_SYSTEM_PROPERTIES, &SceneProperties};
            const XrResult Result = xrGetSystemProperties(HMD->GetInstance(), HMD->GetSystem(), &Properties);
            bProviderUnsupported = XR_FAILED(Result) || SceneProperties.supportsSceneCapture != XR_TRUE;
        }
        if (bPlaneSupported)
        {
            XrSystemSpatialPlanePropertiesPICO PlaneProperties = {XR_TYPE_SYSTEM_SPATIAL_PLANE_PROPERTIES_PICO};
            XrSystemProperties Properties = {XR_TYPE_SYSTEM_PROPERTIES, &PlaneProperties};
            const XrResult Result = xrGetSystemProperties(HMD->GetInstance(), HMD->GetSystem(), &Properties);
            bPlaneSupported = XR_SUCCEEDED(Result) && PlaneProperties.supportsSpatialPlane == XR_TRUE;
        }
        if (bMeshSupported)
        {
            XrSystemSpatialMeshPropertiesPICO MeshProperties = {XR_TYPE_SYSTEM_SPATIAL_MESH_PROPERTIES_PICO};
            XrSystemProperties Properties = {XR_TYPE_SYSTEM_PROPERTIES, &MeshProperties};
            const XrResult Result = xrGetSystemProperties(HMD->GetInstance(), HMD->GetSystem(), &Properties);
            bMeshSupported = XR_SUCCEEDED(Result) && MeshProperties.supportsSpatialMesh == XR_TRUE;
        }
        UE_LOG(LogJXPicoScene, Display, TEXT("JX_ROOM capability capture=%d live=%d mesh=%d"), !bProviderUnsupported, bPlaneSupported, bMeshSupported);
    }
    if (bProviderUnsupported && !bPlaneSupported && !bMeshSupported)
    {
        bQueryRequested = bScanRequested = false;
        SetStatus(TEXT("WALL SCANNING IS UNAVAILABLE ON THIS RUNTIME."));
        return;
    }
    if (!SceneDelegates.IsValid())
    {
        UMRDelegateManagerPICO* Manager = UMRFunctionLibraryPICO::GetMRDelegateManagerPICO();
        Manager->SceneCaptureDataUpdatedDelegate.AddUniqueDynamic(this, &UJXPicoSceneSource::OnSceneDataUpdated);
        Manager->PlaneDataUpdatedDelegate.AddUniqueDynamic(this, &UJXPicoSceneSource::OnPlaneDataUpdated);
        Manager->MeshDataUpdatedDelegate.AddUniqueDynamic(this, &UJXPicoSceneSource::OnMeshChanged);
        SceneDelegates = Manager;
    }

    if (Operation == EOperation::StartMesh || Operation == EOperation::QueryMesh)
    {
        if (Now - OperationStartedAt > QueryTimeoutSeconds)
        {
            if (Operation == EOperation::StartMesh) bMeshOwned = true;
            FinishAction();
            StopMesh();
        }
        return;
    }
    if (Operation == EOperation::StartPlanes || Operation == EOperation::QueryPlanes)
    {
        if (Now - OperationStartedAt > QueryTimeoutSeconds)
        {
            UE_LOG(LogJXPicoScene, Warning, TEXT("JX_ROOM reject=plane_timeout"));
            if (Operation == EOperation::StartPlanes) bPlaneOwned = true;
            FinishAction();
            StopPlanes();
        }
        return;
    }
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
    // A complete cached room need not be reloaded to measure foreground
    // surfaces when returning to the selector.
    if (bEnteredHub && !IsBusy() && !Samples.IsEmpty()) QueuePlanes(true);
    if (Operation != EOperation::None || PermissionDelegate.IsValid() || JXTrialPermissions::CameraRequest.IsValid() ||
        Now < NextOperationTime ||
        (!bQueryRequested && !bScanRequested && !bPlanesRequested && !bMeshRequested))
    {
        return;
    }

    if (!UAndroidPermissionFunctionLibrary::CheckPermission(SpatialPermission))
    {
        InvalidateSamples();
        StopPlanes();
        // Reading the saved room is separate from launching the system scanner.
        if (!bAllowAutomaticRoomPrompts && !bScanRequested && !bForcePlanes && !JXTrialPermissions::IsTrial())
        {
            // Stay idle until an explicit retry or scan. Do not leave the
            // retry UI stuck waiting for a permission prompt we suppressed.
            bQueryRequested = false;
            SetStatus(TEXT("SPATIAL DATA PERMISSION IS REQUIRED."));
            return;
        }
        if (bPermissionPrompted)
        {
            bQueryRequested = bScanRequested = false;
            bForcePlanes=false;
            SetStatus(TEXT("SPATIAL DATA ACCESS DENIED. ENABLE IT TO SCAN THE ROOM."));
            return;
        }
        if (Now<JXTrialPermissions::NextPrompt) return;
        bPermissionPrompted = true;
        SetStatus(TEXT("ALLOW SPATIAL DATA SO THE GAME CAN READ YOUR ROOM."));
        UAndroidPermissionCallbackProxy* Proxy = UAndroidPermissionCallbackProxy::GetInstance();
        if (Proxy)
        {
            PermissionProxy = Proxy;
            PermissionDelegate = Proxy->OnPermissionsGrantedDelegate.AddUObject(this, &UJXPicoSceneSource::OnPermissionResult);
        }
        UE_LOG(LogJXPicoScene,Display,TEXT("JX_ROOM requesting spatial permission"));
        if (!Proxy || !UAndroidPermissionFunctionLibrary::AcquirePermissions({SpatialPermission}))
        {
            RemovePermissionListener();
            bQueryRequested = false;
            bScanRequested = false;
            SetStatus(TEXT("SPATIAL DATA PERMISSION IS UNAVAILABLE."));
        }
        return;
    }

    // Room capture returns a completion code, not the chosen wall. Refresh
    // our provider after the system UI relinquishes focus, outside callbacks.
    if (bReloadCapture && bQueryRequested)
    {
        bReloadCapture = false;
        if (bCaptureOwned && UMRFunctionLibraryPICO::GetSceneCaptureServiceStatePICO() == EMRStatePICO::Running)
        {
            EResultPICO EndResult = EResultPICO::XR_Error_Unknown_PICO;
            const bool Closed=UMRFunctionLibraryPICO::CloseSceneCaptureServicePICO(EndResult);
            UE_LOG(LogJXPicoScene, Display, TEXT("JX_ROOM reload stopped=%d result=%d"), Closed, int32(EndResult));
            if (Closed)
            {
                bCaptureOwned=false;
                NextOperationTime=Now+.2;
                return;
            }
        }
    }
    if (bMeshRequested && !bScanRequested && !bQueryRequested)
    {
        PumpMesh();
    }
    else if (bProviderUnsupported && bQueryRequested)
    {
        bQueryRequested = false;
        QueuePlanes();
    }
    else if (bPlanesRequested && !bScanRequested && !bQueryRequested)
    {
        PumpPlanes();
    }
    else if (UMRFunctionLibraryPICO::GetSceneCaptureServiceStatePICO() != EMRStatePICO::Running)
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

bool UJXPicoSceneSource::CanScan() const
{
    return bHub && bCanLocalize && bSceneExtensionsEnabled && !bProviderUnsupported &&
        Operation != EOperation::Scan && !bScanRequested && !PermissionDelegate.IsValid() &&
        !JXTrialPermissions::CameraRequest.IsValid();
}

bool UJXPicoSceneSource::IsBusy() const
{
    return Operation != EOperation::None || PermissionDelegate.IsValid() || JXTrialPermissions::CameraRequest.IsValid() ||
        (bHub && bCanLocalize && (bQueryRequested || bScanRequested || bPlanesRequested || bMeshRequested));
}

bool UJXPicoSceneSource::RequestRefresh()
{
    if (!bHub || IsBusy() || !bCanLocalize || (bProviderUnsupported && !bPlaneSupported)) return false;
    InvalidateSamples();
    if (!JXTrialPermissions::IsTrial()) bPermissionPrompted = false;
    bQueryRequested = true;
    bForcePlanes = true;
    QueryRetries = 0;
    NextOperationTime = 0.;
    return true;
}

bool UJXPicoSceneSource::RequestScan()
{
    if (Operation == EOperation::Scan || bScanRequested) return true;
    if (!CanScan()) return false;
    InvalidateSamples();
    StopPlanes();
    if (!JXTrialPermissions::IsTrial()) bPermissionPrompted = false;
    bForcePlanes = false;
    bScanRequested = true;
    QueryRetries = 0;
    NextOperationTime = 0.0;
    return true;
}

bool UJXPicoSceneSource::CanCommitQuery() const
{
    IOpenXRHMD* HMD = GetOpenXRHMD();
    return bHub && bCanLocalize && !bScanRequested && !bQueryRequested && HMD && HMD->IsFocused() &&
        HMD->GetSession() == ActiveSession && QueryOriginRevision == CurrentOriginRevision;
}

void UJXPicoSceneSource::QueuePlanes(bool bForLensOnly)
{
    bForcePlanes = false;
    if (!bPlaneSupported || bScanRequested || bQueryRequested || !bHub || !bCanLocalize) return;
    bLensOnlyProbe = bForLensOnly;
    ClearLensOccluders();
    PlaneAttempts = 0;
    PreviousEvidence.Reset();
    bPlanesRequested = true;
    NextOperationTime = 0.;
    SetStatus(TEXT("CHECKING FOR LIVE WALLS."));
}

void UJXPicoSceneSource::PumpPlanes()
{
    QueryOriginRevision = CurrentOriginRevision;
    OperationStartedAt = FPlatformTime::Seconds();
    if (!bPlaneOwned)
    {
        // Do not take over a running provider owned by another MR client.
        if (UMRFunctionLibraryPICO::GetSpatialPlaneScanningStatePICO() == EMRStatePICO::Running)
        {
            bPlanesRequested = false;
            UE_LOG(LogJXPicoScene, Display, TEXT("JX_ROOM reject=provider_in_use"));
            return;
        }
        auto* Action = ULaunchSpatialPlaneScanningPICO_AsyncAction::LaunchSpatialPlaneScanningPICO_Async();
        ActiveAction = Action;
        Operation = EOperation::StartPlanes;
        Action->OnSuccess.AddDynamic(this, &UJXPicoSceneSource::OnPlanesStarted);
        Action->OnFailure.AddDynamic(this, &UJXPicoSceneSource::OnPlaneFailure);
        Action->Activate();
        return;
    }

    PlaneNotBefore = OperationStartedAt + .72;
    ++PlaneAttempts;
    auto* Action = URequestSpatialPlanePICO_AsyncAction::RequestSpatialPlaneInfosPICO_Async();
    ActiveAction = Action;
    Operation = EOperation::QueryPlanes;
    Action->OnSuccess.AddDynamic(this, &UJXPicoSceneSource::OnPlanesQueried);
    Action->OnFailure.AddDynamic(this, &UJXPicoSceneSource::OnPlaneFailure);
    Action->Activate();
}

void UJXPicoSceneSource::StopPlanes()
{
    StopMesh();
    bPlanesRequested = false;
    if (!bPlaneOwned) return;
    bPlaneOwned = false;
    IOpenXRHMD* HMD = GetOpenXRHMD();
    if (!HMD || !ActiveSession || HMD->GetSession() != ActiveSession) return;
    EResultPICO Result = EResultPICO::XR_Error_Unknown_PICO;
    const bool bStopped = UMRFunctionLibraryPICO::CloseSpatialPlaneScanningPICO(Result);
    UE_LOG(LogJXPicoScene, Display, TEXT("JX_ROOM live stop=%d result=%d"), bStopped, int32(Result));
}

void UJXPicoSceneSource::OnPlanesStarted(EResultPICO Result)
{
    FinishAction();
    bPlaneOwned = true;
    PlaneNotBefore = FPlatformTime::Seconds() + .65;
    UE_LOG(LogJXPicoScene, Display, TEXT("JX_ROOM live started result=%d"), int32(Result));
    if (!bPlanesRequested || !CanCommitQuery())
    {
        StopPlanes();
        return;
    }
    NextOperationTime = FPlatformTime::Seconds() + PlaneDelaySeconds;
}

void UJXPicoSceneSource::OnPlaneDataUpdated()
{
    // Never query OpenXR from within the runtime callback.
    if (bPlanesRequested && bPlaneOwned && Operation == EOperation::None)
        NextOperationTime = FMath::Max(PlaneNotBefore, FMath::Min(NextOperationTime, FPlatformTime::Seconds() + .12));
}

void UJXPicoSceneSource::OnPlaneFailure(EResultPICO Result)
{
    PreviousEvidence.Reset();
    const bool bQuery = Operation == EOperation::QueryPlanes;
    FinishAction();
    UE_LOG(LogJXPicoScene, Warning, TEXT("JX_ROOM reject=plane_provider result=%d attempt=%d"), int32(Result), PlaneAttempts);
    // The runtime can signal a transient failure before its first data event.
    // Keep our provider alive, but bound attempts and never restart it here.
    if (bQuery && bPlanesRequested && bPlaneOwned && PlaneAttempts < MaximumPlaneQueries &&
        Result == EResultPICO::XR_Error_RuntimeFailure)
    {
        NextOperationTime = FPlatformTime::Seconds() + PlaneDelaySeconds;
        return;
    }
    StopPlanes();
    SetStatus(TEXT("LIVE WALLS UNAVAILABLE. CHECK THE SAVED ROOM."));
}

void UJXPicoSceneSource::OnPlanesQueried(EResultPICO Result, const TArray<FSpatialPlaneInfoPICO>& Planes)
{
    if (Operation != EOperation::QueryPlanes || PendingQuery) return;
    PendingQuery = [this, Result, Data = Planes] { CommitPlanes(Result, Data); };
}

void UJXPicoSceneSource::ClearLensOccluders()
{
    LensOccluders.Reset();
    FreshLensPlanes.Reset();
}

void UJXPicoSceneSource::UpdateLensOccluders(const TArray<FSpatialPlaneInfoPICO>& Planes,
    const FTransform& Inverse, double Units, const FVector& EyeMeters)
{
    struct FCandidate
    {
        FJXLensOccluder Surface;
        int32 Rank;
        double DistanceSquared;
        ESemanticLabelPICO Label;
    };
    TArray<FCandidate, TInlineAllocator<8>> Candidates;
    TMap<FSpatialUUIDPICO, int64> Current;
    for (const auto& Plane : Planes)
    {
        if (!Plane.UUID.IsValid() || Plane.State == ESpatialMeshStatePICO::Removed) continue;
        // A Stable packet is a cached world pose. Accept it only if this
        // same provider run previously delivered the exact measurement.
        const int64* Known = FreshLensPlanes.Find(Plane.UUID);
        const bool Fresh = Plane.State == ESpatialMeshStatePICO::Added || Plane.State == ESpatialMeshStatePICO::Updated;
        if (!Fresh && (!Known || *Known != Plane.UpdateTime)) continue;
        FJXLensOccluder Surface;
        if (!LensSurface(Plane, Inverse, Units, Surface)) continue;
        const double D2 = FVector::DistSquared(EyeMeters, Surface.CenterMeters);
        if (D2 > 16.) continue;
        Current.Add(Plane.UUID, Plane.UpdateTime);
        const int32 Rank = Plane.Semantic == ESemanticLabelPICO::Screen ? 0 :
            Plane.Semantic == ESemanticLabelPICO::Table ? 1 : 2;
        Candidates.Add(FCandidate{Surface, Rank, D2, Plane.Semantic});
    }
    FreshLensPlanes = MoveTemp(Current);
    Candidates.Sort([](const FCandidate& A, const FCandidate& B)
    {
        return A.Rank != B.Rank ? A.Rank < B.Rank : A.DistanceSquared < B.DistanceSquared;
    });
    const int32 Previous = LensOccluders.Num();
    LensOccluders.Reset();
    for (const FCandidate& C : Candidates)
    {
        const auto& S = C.Surface;
        if (LensOccluders.ContainsByPredicate([&S](const FJXLensOccluder& Existing)
            { return FVector::DistSquared(S.CenterMeters, Existing.CenterMeters) < .0025; })) continue;
        LensOccluders.Add(S);
        if (LensOccluders.Num() == 2) break;
    }
    if (Previous != LensOccluders.Num() || !LensOccluders.IsEmpty())
    {
        UE_LOG(LogJXPicoScene, Display, TEXT("JX_LENS foreground count=%d firstLabel=%d nearestCm=%.1f"),
            LensOccluders.Num(), Candidates.IsEmpty() ? -1 : int32(Candidates[0].Label),
            Candidates.IsEmpty() ? 0. : 100. * FMath::Sqrt(Candidates[0].DistanceSquared));
    }
}

void UJXPicoSceneSource::CommitPlanes(EResultPICO Result, const TArray<FSpatialPlaneInfoPICO>& Planes)
{
    UE_LOG(LogJXPicoScene, Display, TEXT("JX_ROOM tick=CommitPlanes count=%d"), Planes.Num());
    FinishAction();
    IXRTrackingSystem* Tracking = GetTrackingSystem();
    if (!bPlanesRequested || !CanCommitQuery() || !Tracking || !Tracking->HasValidTrackingPosition() ||
        !UAndroidPermissionFunctionLibrary::CheckPermission(SpatialPermission))
    {
        ClearLensOccluders();
        StopPlanes();
        return;
    }
    const double Units = Tracking->GetWorldToMetersScale();
    const FTransform Origin = Tracking->GetTrackingToWorldTransform();
    if (Origin.ContainsNaN() || !Origin.IsRotationNormalized() || !FMath::IsFinite(Units) || Units <= 0.)
    {
        ClearLensOccluders();
        StopPlanes();
        return;
    }
    int32 Accepted = 0, Filtered = 0, Stale = 0;
    const FTransform Inverse = Origin.Inverse();
    FQuat Head;
    FVector Eye;
    if (Tracking->GetCurrentPose(IXRTrackingSystem::HMDDeviceId, Head, Eye) && !Eye.ContainsNaN())
        UpdateLensOccluders(Planes, Inverse, Units, Eye / Units);
    else
        ClearLensOccluders();
    if (bLensOnlyProbe)
    {
        if (LensOccluders.Num() < 2 && PlaneAttempts < MaximumPlaneQueries)
        {
            NextOperationTime = FPlatformTime::Seconds() + PlaneDelaySeconds;
            return;
        }
        StopPlanes();
        SetStatus(TEXT(""));
        return;
    }
    FWallEvidence Evidence(BoundaryHints,CaptureExclusions);
    for (const FSpatialPlaneInfoPICO& Plane : Planes)
    {
        if (!BoundaryHints.IsEmpty() && Plane.UUID.IsValid() && Plane.PlanePose.IsValid() &&
            !Plane.PlanePose.Equals(FTransform::Identity) && Plane.State!=ESpatialMeshStatePICO::Removed &&
            Plane.PlaneOrientation==EPlaneOrientationPICO::Vertical && Plane.Indices.Num()%3==0)
        {
            const FTransform Local=Plane.PlanePose*Inverse;
            const auto& V=Plane.Vertices;
            for (int32 I=0; I<Plane.Indices.Num(); I+=3)
            {
                const int32 A=Plane.Indices[I],B=Plane.Indices[I+1],C=Plane.Indices[I+2];
                if (!V.IsValidIndex(A) || !V.IsValidIndex(B) || !V.IsValidIndex(C)) continue;
                Evidence.Face(Local.TransformPosition(V[A])/Units,Local.TransformPosition(V[B])/Units,
                    Local.TransformPosition(V[C])/Units,Plane.Semantic,Plane.State);
            }
        }
        // PICO retains Stable entries in world coordinates across provider restarts.
        // After a recenter only fresh poses are safe to map back to tracking space.
        if ((Plane.State != ESpatialMeshStatePICO::Added && Plane.State != ESpatialMeshStatePICO::Updated) ||
            !Plane.UUID.IsValid() || Plane.PlaneOrientation != EPlaneOrientationPICO::Vertical ||
            Plane.Semantic != ESemanticLabelPICO::Wall)
        {
            if (Plane.State == ESpatialMeshStatePICO::Stable || Plane.State == ESpatialMeshStatePICO::Removed) ++Stale;
            else ++Filtered;
            UE_LOG(LogJXPicoScene, Display, TEXT("JX_ROOM reject=live_filter semantic=%d orientation=%d state=%d points=%d size=%.1fx%.1f"),
                int32(Plane.Semantic), int32(Plane.PlaneOrientation), int32(Plane.State), Plane.Vertices.Num(),
                Plane.BoundingBox.Extent.Width, Plane.BoundingBox.Extent.Height);
            continue;
        }
        FJXPicoRoomSample Sample;
        if (!UprightWall(Plane.PlanePose, Inverse, Units, Plane.Vertices, &Plane.BoundingBox, true, Sample)) continue;
        Samples.Add(Sample);
        ++Accepted;
    }
    Accepted+=Evidence.Publish(PreviousEvidence,Samples,TEXT("live"));
    UE_LOG(LogJXPicoScene, Display, TEXT("JX_ROOM live result=%d attempt=%d planes=%d walls=%d stale=%d filtered=%d"),
        int32(Result), PlaneAttempts, Planes.Num(), Accepted, Stale, Filtered);
    if (Accepted > 0) ++SnapshotRevision;
    if ((Accepted == 0 || (!PreviousEvidence.IsEmpty() && PlaneAttempts==1)) && PlaneAttempts < MaximumPlaneQueries)
    {
        NextOperationTime = FPlatformTime::Seconds() + PlaneDelaySeconds;
        return;
    }
    StopPlanes();
    SetStatus(Samples.ContainsByPredicate([](const FJXPicoRoomSample& S) { return S.bWall; })
        ? TEXT("") : TEXT("NO PHYSICAL WALLS FOUND. REQUEST A NEW ROOM SCAN."));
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
    // The system scan also shows room boundaries. Count them separately
    // so an annotated boundary can never stand in for a measured wall.
    LoadInfo.SemanticFilter.Add(ESemanticLabelPICO::VirtualWall);
    LoadInfo.SemanticFilter.Add(ESemanticLabelPICO::Door);
    LoadInfo.SemanticFilter.Add(ESemanticLabelPICO::Window);
    LoadInfo.SemanticFilter.Add(ESemanticLabelPICO::Opening);
    LoadInfo.SemanticFilter.Add(ESemanticLabelPICO::Curtain);
    LoadInfo.SemanticFilter.Add(ESemanticLabelPICO::Floor);
    LoadInfo.SemanticFilter.Add(ESemanticLabelPICO::Ceiling);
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
    bCaptureOwned = true;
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
        QueuePlanes();
        SetStatus(TEXT("ROOM CAPTURE IS UNAVAILABLE ON THIS DEVICE."));
        return;
    }
    RetryQuery(TEXT("PICO ROOM CAPTURE COULD NOT START. REQUEST A NEW SCAN."));
}

void UJXPicoSceneSource::OnSceneQueried(EResultPICO Result, const TArray<FMRSceneInfoPICO>& SceneInfos)
{
    if (Operation != EOperation::Query || PendingQuery) return;
    PendingQuery = [this, Result, Data = SceneInfos] { CommitScene(Result, Data); };
}

void UJXPicoSceneSource::CommitScene(EResultPICO Result, const TArray<FMRSceneInfoPICO>& SceneInfos)
{
    UE_LOG(LogJXPicoScene, Display, TEXT("JX_ROOM tick=CommitScene count=%d"), SceneInfos.Num());
    FinishAction();
    IXRTrackingSystem* Tracking = GetTrackingSystem();
    if (!CanCommitQuery() || !Tracking || !Tracking->HasValidTrackingPosition())
    {
        bQueryRequested = true;
        return;
    }

    const FTransform TrackingToWorld = Tracking->GetTrackingToWorldTransform();
    const double WorldToMeters = Tracking->GetWorldToMetersScale();
    if (TrackingToWorld.ContainsNaN() || !TrackingToWorld.IsRotationNormalized() ||
        !FMath::IsFinite(WorldToMeters) || WorldToMeters <= 0.0)
    {
        RetryQuery(TEXT("ROOM TRACKING IS UNAVAILABLE. REQUEST A NEW SCAN."));
        return;
    }

    TArray<FJXPicoRoomSample> NewSamples;
    BoundaryHints.Reset();
    CaptureExclusions.Reset();
    PreviousEvidence.Reset();
    TSet<FSpatialUUIDPICO> Seen;
    int32 WallCount = 0, Boundaries = 0, Floors = 0, Ceilings = 0;
    const FTransform WorldToTracking = TrackingToWorld.Inverse();
    for (const FMRSceneInfoPICO& Scene : SceneInfos)
    {
        FJXPicoRoomSample Sample;
        const bool bBoundary=Scene.Semantic==ESemanticLabelPICO::VirtualWall;
        if (bBoundary || Scene.Semantic==ESemanticLabelPICO::Door || Scene.Semantic==ESemanticLabelPICO::Window ||
            Scene.Semantic==ESemanticLabelPICO::Opening || Scene.Semantic==ESemanticLabelPICO::Curtain)
        {
            if (bBoundary) ++Boundaries;
            if (!Scene.UUID.IsValid()) continue;
            TArray<FVector> Polygon;
            UMRFunctionLibraryPICO::GetSceneBoundingPolygonPICO(Scene.UUID,Polygon);
            FBoundingBox2DPICO Box;
            const bool bBox=UMRFunctionLibraryPICO::GetSceneBoundingBox2DPICO(Scene.UUID,Box);
            if (UprightWall(Scene.ScenePose,WorldToTracking,WorldToMeters,Polygon,bBox?&Box:nullptr,false,Sample,true))
            {
                if (bBoundary) BoundaryHints.Add(Sample);
                else CaptureExclusions.Add(SampleBox(Sample));
            }
            continue;
        }
        if (Scene.Semantic == ESemanticLabelPICO::Floor) { ++Floors; continue; }
        if (Scene.Semantic == ESemanticLabelPICO::Ceiling) { ++Ceilings; continue; }
        if (!Seen.Contains(Scene.UUID) && MakeRoomSample(Scene, WorldToTracking, WorldToMeters, Sample))
        {
            Seen.Add(Scene.UUID);
            NewSamples.Add(Sample);
            if (Sample.bWall) ++WallCount;
            else CaptureExclusions.Add(SampleBox(Sample));
        }
        else
        {
            UE_LOG(LogJXPicoScene, Display, TEXT("JX_ROOM reject=scene semantic=%d kind=%d duplicate=%d valid=%d"),
                int32(Scene.Semantic), int32(Scene.SceneType), Seen.Contains(Scene.UUID), Scene.UUID.IsValid());
        }
    }

    UE_LOG(LogJXPicoScene, Display, TEXT("JX_ROOM capture result=%d entities=%d obstacles=%d walls=%d boundaries=%d floors=%d ceilings=%d"),
        static_cast<int32>(Result), SceneInfos.Num(), NewSamples.Num()-WallCount, WallCount, Boundaries, Floors, Ceilings);
    UE_LOG(LogJXPicoScene,Display,TEXT("JX_ROOM boundaryHints=%d exclusionZones=%d"),BoundaryHints.Num(),CaptureExclusions.Num());
    if (NewSamples.IsEmpty() && BoundaryHints.IsEmpty())
    {
        InvalidateSamples();
        if (bPlaneSupported || (SceneInfos.IsEmpty() && QueryRetries >= MaximumRetries)) PrepareMissingRoom();
        else RetryQuery(TEXT("NO USABLE WALLS OR OBJECTS. REQUEST A NEW ROOM SCAN."));
        return;
    }

    Samples = MoveTemp(NewSamples);
    ++SnapshotRevision;
    QueryRetries = 0;
    SetStatus(TEXT(""));
    QueuePlanes(WallCount >= 4 && !bForcePlanes);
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
        bReloadCapture = true;
        OnSceneDataUpdated();
        SetStatus(TEXT("LOADING THE NEW ROOM SCAN."));
        return;
    }
    SetStatus(TEXT("ROOM SCAN WAS NOT SAVED. REQUEST A NEW SCAN."));
}

void UJXPicoSceneSource::OnSceneDataUpdated()
{
    StopPlanes();
    InvalidateSamples();
    bQueryRequested = true;
    QueryRetries = 0;
    NextOperationTime = FPlatformTime::Seconds() + RetryDelaySeconds;
}

void UJXPicoSceneSource::PrepareMissingRoom()
{
    if (bPlaneSupported)
    {
        QueuePlanes();
        return;
    }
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
    QueuePlanes();
}

void UJXPicoSceneSource::OnPermissionResult(const TArray<FString>& Permissions, const TArray<bool>& Decisions)
{
    const int32 Index = Permissions.IndexOfByKey(FString(SpatialPermission));
    if (Index == INDEX_NONE && !Permissions.IsEmpty()) return;
    RemovePermissionListener();
    JXTrialPermissions::NextPrompt=FPlatformTime::Seconds()+.75;
    UE_LOG(LogJXPicoScene,Display,TEXT("JX_ROOM spatial permission granted=%d"),Decisions.IsValidIndex(Index) && Decisions[Index]);
    if (Decisions.IsValidIndex(Index) && Decisions[Index])
    {
        NextOperationTime = FPlatformTime::Seconds() + RetryDelaySeconds;
        SetStatus(TEXT("SPATIAL DATA ACCESS GRANTED."));
    }
    else
    {
        bQueryRequested = false;
        bScanRequested = false;
        bForcePlanes = false;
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
    BoundaryHints.Reset();
    CaptureExclusions.Reset();
    PreviousEvidence.Reset();
    ClearLensOccluders();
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
    PendingQuery = nullptr;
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
    else if (auto* Planes = Cast<ULaunchSpatialPlaneScanningPICO_AsyncAction>(ActiveAction.Get()))
    {
        Planes->OnSuccess.RemoveAll(this);
        Planes->OnFailure.RemoveAll(this);
    }
    else if (auto* PlaneQuery = Cast<URequestSpatialPlanePICO_AsyncAction>(ActiveAction.Get()))
    {
        PlaneQuery->OnSuccess.RemoveAll(this);
        PlaneQuery->OnFailure.RemoveAll(this);
    }
    else if (auto* StartMesh = Cast<ULaunchSpatialMeshScanningPICO_AsyncAction>(ActiveAction.Get()))
    {
        StartMesh->OnSuccess.RemoveAll(this);
        StartMesh->OnFailure.RemoveAll(this);
    }
    else if (auto* MeshRequest = Cast<URequestSpatialMeshPICO_AsyncAction>(ActiveAction.Get()))
    {
        MeshRequest->OnSuccess.RemoveAll(this);
        MeshRequest->OnFailure.RemoveAll(this);
    }
    if (ActiveAction) ActiveAction->SetReadyToDestroy();
    ActiveAction = nullptr;
    Operation = EOperation::None;
}

void UJXPicoSceneSource::Deinitialize()
{
    ClearLensOccluders();
    StopPlanes();
    RemovePermissionListener();
    if (UMRDelegateManagerPICO* Manager = SceneDelegates.Get())
    {
        Manager->SceneCaptureDataUpdatedDelegate.RemoveAll(this);
        Manager->PlaneDataUpdatedDelegate.RemoveAll(this);
        Manager->MeshDataUpdatedDelegate.RemoveAll(this);
    }
    FinishAction();
    IOpenXRHMD* HMD = GetOpenXRHMD();
    if (HMD && bCaptureOwned && bSceneExtensionsEnabled && ActiveSession && HMD->GetSession() == ActiveSession &&
        UMRFunctionLibraryPICO::GetSceneCaptureServiceStatePICO() == EMRStatePICO::Running)
    {
        EResultPICO Result = EResultPICO::XR_Error_Unknown_PICO;
        UMRFunctionLibraryPICO::CloseSceneCaptureServicePICO(Result);
    }
    Super::Deinitialize();
}

// A single, bounded fallback after the scene and plane providers have had
// their turn. No meshing in the selector, or while a level is running.
bool UJXPicoSceneSource::RequestWallMesh()
{
    if (!bMeshSupported || !bHub || !bCanLocalize || IsBusy() ||
        !UAndroidPermissionFunctionLibrary::CheckPermission(SpatialPermission) ||
        UMRFunctionLibraryPICO::GetSpatialMeshScanningStatePICO() == EMRStatePICO::Running) return false;
    bMeshRequested = true;
    MeshAttempts = 0;
    PreviousEvidence.Reset();
    PreviousMeshWalls.Reset();
    NextOperationTime = FPlatformTime::Seconds() + .1;
    return true;
}

void UJXPicoSceneSource::PumpMesh()
{
    QueryOriginRevision = CurrentOriginRevision;
    OperationStartedAt = FPlatformTime::Seconds();
    if (!bMeshOwned)
    {
        if (UMRFunctionLibraryPICO::GetSpatialMeshScanningStatePICO() == EMRStatePICO::Running)
        {
            bMeshRequested = false;
            return;
        }
        UMRFunctionLibraryPICO::ResetSpatialMeshInfosStatePICO();
        auto* Action = ULaunchSpatialMeshScanningPICO_AsyncAction::LaunchSpatialMeshScanningPICO_Async();
        ActiveAction = Action;
        Operation = EOperation::StartMesh;
        Action->OnSuccess.AddDynamic(this,&UJXPicoSceneSource::OnMeshStarted);
        Action->OnFailure.AddDynamic(this,&UJXPicoSceneSource::OnMeshFailure);
        Action->Activate();
        return;
    }
    ++MeshAttempts;
    auto* Action = URequestSpatialMeshPICO_AsyncAction::RequestSpatialMeshInfosPICO_Async();
    ActiveAction = Action;
    Operation = EOperation::QueryMesh;
    Action->OnSuccess.AddDynamic(this,&UJXPicoSceneSource::OnMeshQueried);
    Action->OnFailure.AddDynamic(this,&UJXPicoSceneSource::OnMeshFailure);
    Action->Activate();
}

void UJXPicoSceneSource::StopMesh()
{
    bMeshRequested = false;
    PreviousMeshWalls.Reset();
    if (!bMeshOwned) return;
    bMeshOwned = false;
    IOpenXRHMD* HMD = GetOpenXRHMD();
    if (!HMD || !ActiveSession || HMD->GetSession() != ActiveSession) return;
    EResultPICO Result = EResultPICO::XR_Error_Unknown_PICO;
    const bool Stopped = UMRFunctionLibraryPICO::CloseSpatialMeshScanningPICO(Result);
    UE_LOG(LogJXPicoScene,Display,TEXT("JX_ROOM mesh stop=%d result=%d"),Stopped,int32(Result));
}

void UJXPicoSceneSource::OnMeshStarted(EResultPICO Result)
{
    FinishAction();
    bMeshOwned = true;
    if (!bMeshRequested || !CanCommitQuery()) { StopMesh(); return; }
    UE_LOG(LogJXPicoScene,Display,TEXT("JX_ROOM mesh started result=%d"),int32(Result));
    MeshNotBefore = FPlatformTime::Seconds() + 1.;
    NextOperationTime = MeshNotBefore + .85;
}

void UJXPicoSceneSource::OnMeshChanged()
{
    if (bMeshRequested && bMeshOwned && Operation == EOperation::None)
        NextOperationTime = FMath::Max(MeshNotBefore,FMath::Min(NextOperationTime,FPlatformTime::Seconds()+.1));
}

void UJXPicoSceneSource::OnMeshFailure(EResultPICO Result)
{
    PreviousEvidence.Reset();
    FinishAction();
    UE_LOG(LogJXPicoScene,Display,TEXT("JX_ROOM mesh failed=%d attempt=%d"),int32(Result),MeshAttempts);
    if (!bMeshRequested || !bMeshOwned || MeshAttempts >= 4 || Result != EResultPICO::XR_Error_RuntimeFailure)
    {
        StopMesh();
        return;
    }
    MeshNotBefore = FPlatformTime::Seconds() + .8;
    NextOperationTime = MeshNotBefore + .65;
}

void UJXPicoSceneSource::OnMeshQueried(EResultPICO Result,const TArray<FSpatialMeshInfoPICO>& Infos)
{
    if (Operation != EOperation::QueryMesh || PendingQuery) return;
    PendingQuery = [this,Data=Infos]{ CommitMesh(Data); };
}

void UJXPicoSceneSource::CommitMesh(const TArray<FSpatialMeshInfoPICO>& Infos)
{
    FinishAction();
    auto* XR = GEngine ? GEngine->XRSystem.Get() : nullptr;
    if (!bMeshRequested || !CanCommitQuery() || !XR || !XR->HasValidTrackingPosition())
    {
        StopMesh();
        return;
    }
    const FTransform Origin=XR->GetTrackingToWorldTransform();
    const double Units=XR->GetWorldToMetersScale();
    if (Origin.ContainsNaN() || !FMath::IsFinite(Units) || Units<=0.) { StopMesh(); return; }
    const FTransform Inv=Origin.Inverse();
    JXWallMesh::FBuilder Builder;
    FWallEvidence Evidence(BoundaryHints,CaptureExclusions);
    JXWallMesh::FBuilder Unclassified(true);
    for (const auto& Block : CaptureExclusions) Unclassified.Exclude(Block);
    int32 Tagged=0,Triangles=0,WallFaces=0,Missing=0,Invalid=0,RawLabels=0;
    for (const auto& M : Infos)
    {
        if (!M.UUID.IsValid() || M.State==ESpatialMeshStatePICO::Removed || !M.MeshPose.IsValid()) continue;
        const int32 N=M.Indices.Num()/3;
        Triangles+=N;
        if (N==0 || M.Indices.Num()!=3*N) continue;
        RawLabels+=M.Semantics.Num();
        const bool Labelled=M.Semantics.Num()==N;
        // Some runtimes expose geometry only. Never reinterpret malformed
        // label arrays or an explicit non-wall label as unclassified.
        if (!Labelled && !M.Semantics.IsEmpty() &&
            !(M.Semantics.Num()==1 && M.Semantics[0]==ESemanticLabelPICO::Unknown))
        {
            ++Invalid;
            continue;
        }
        if (Labelled) Tagged+=N;
        else Missing+=N;
        const FTransform Local=M.MeshPose*Inv;
        for (int32 I=0;I<N;++I)
        {
            const auto Kind=Labelled ? M.Semantics[I] : ESemanticLabelPICO::Unknown;
            if (Kind!=ESemanticLabelPICO::Unknown && Kind!=ESemanticLabelPICO::Wall && BoundaryHints.IsEmpty()) continue;
            const int32 A=M.Indices[I*3],B=M.Indices[I*3+1],C=M.Indices[I*3+2];
            if (!M.Vertices.IsValidIndex(A) || !M.Vertices.IsValidIndex(B) || !M.Vertices.IsValidIndex(C)) continue;
            const FVector P=Local.TransformPosition(M.Vertices[A])/Units;
            const FVector Q=Local.TransformPosition(M.Vertices[B])/Units;
            const FVector R=Local.TransformPosition(M.Vertices[C])/Units;
            Evidence.Face(P,Q,R,Kind,M.State);
            if (Kind==ESemanticLabelPICO::Unknown && BoundaryHints.IsEmpty())
                Unclassified.Add(P,Q,R);
            if (Kind!=ESemanticLabelPICO::Wall) continue;
            Builder.Add(P,Q,R);
            ++WallFaces;
        }
    }
    TArray<FJXPicoRoomSample> Current;
    int32 Confirmed=0;
    auto Patches=Builder.Resolve();
    const int32 SemanticCount=Patches.Num();
    auto Geometry=Unclassified.Resolve();
    for (const auto& W : Geometry)
    {
        const bool Large=JXWallMesh::IsStructuralPatch(W);
        UE_LOG(LogJXPicoScene,Display,TEXT("JX_ROOM patch structural=%d center=%s width=%.3f height=%.3f tangent=%.2f"),
            int32(Large),*W.Center.ToString(),W.Width,W.Height,W.Along.Rotation().Yaw);
        if (Large) Patches.Add(W);
    }
    UE_LOG(LogJXPicoScene,Display,TEXT("JX_ROOM geometry labels=%d untagged=%d invalid=%d vertical=%d groups=%d candidates=%d patches=%d structural=%d"),
        RawLabels,Missing,Invalid,Unclassified.Stats.ValidFaces,Unclassified.Stats.Groups,
        Unclassified.Stats.Candidates,Geometry.Num(),Patches.Num()-SemanticCount);
    for (int32 Index=0; Index<Patches.Num(); ++Index)
    {
        const auto& W=Patches[Index];
        const bool Geometric=Index>=SemanticCount;
        FJXPicoRoomSample Wall;
        Wall.CenterMeters=W.Center;
        Wall.Rotation=W.Along.Rotation().Quaternion();
        Wall.SizeMeters=FVector(W.Width,0.,W.Height);
        Wall.bWall=Wall.bLivePlane=true;
        Current.Add(Wall);
        const auto SameSurface=[&W,Geometric](const FJXPicoRoomSample& P)
        {
            if (Geometric)
                return JXWallMesh::Corroborates(W,{P.CenterMeters,P.Rotation.GetAxisX(),P.SizeMeters.X,P.SizeMeters.Z},true);
            const FVector Delta=W.Center-P.CenterMeters;
            const FVector N=W.Along^FVector::UpVector;
            return FMath::Abs(P.Rotation.GetAxisX()|W.Along)>.996 &&
                FMath::Abs(Delta|N)<.065 && FMath::Abs(Delta|W.Along)<.40*FMath::Min(P.SizeMeters.X,W.Width) &&
                FMath::Abs(Delta.Z)<.40*FMath::Min(P.SizeMeters.Z,W.Height);
        };
        if (!PreviousMeshWalls.ContainsByPredicate(SameSurface)) continue;
        ++Confirmed;
        // A partial capture or a lintel can share the same plane as the
        // newly observed segment without spanning the eye-height ray.
        if (Samples.ContainsByPredicate([&](const FJXPicoRoomSample& P)
        {
            return P.bWall && SameSurface(P) && P.CenterMeters.Equals(W.Center,.035) &&
                P.SizeMeters.X+.01>=W.Width && P.SizeMeters.Z+.01>=W.Height;
        })) continue;
        UE_LOG(LogJXPicoScene,Display,TEXT("JX_ROOM wall source=%s centerMeters=%s width=%.3f height=%.3f tangentYaw=%.2f"),
            Geometric?TEXT("mesh_geometry"):TEXT("mesh"),*W.Center.ToString(),W.Width,W.Height,W.Along.Rotation().Yaw);
        Samples.Add(Wall);
        ++SnapshotRevision;
    }
    UE_LOG(LogJXPicoScene,Display,TEXT("JX_ROOM mesh attempt=%d chunks=%d triangles=%d tagged=%d wallFaces=%d planes=%d confirmed=%d vertical=%d groups=%d candidates=%d recovered=%d"),
        MeshAttempts,Infos.Num(),Triangles,Tagged,WallFaces,Current.Num(),Confirmed,Builder.Stats.ValidFaces,
        Builder.Stats.Groups,Builder.Stats.Candidates,Builder.Stats.Recovered);
    if (Evidence.Publish(PreviousEvidence,Samples,TEXT("mesh"))>0) ++SnapshotRevision;
    // On a cold start the first useful data can arrive on query four.
    // Give that snapshot a bounded chance to be confirmed before stopping.
    if (MeshAttempts>=4 && (Confirmed || Current.IsEmpty() || MeshAttempts>=6)) { StopMesh(); return; }
    PreviousMeshWalls=MoveTemp(Current);
    MeshNotBefore=FPlatformTime::Seconds()+.7;
    NextOperationTime=MeshNotBefore+.55;
}
