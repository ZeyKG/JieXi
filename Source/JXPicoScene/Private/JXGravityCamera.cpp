#include "JXGravityCamera.h"
#include "PICO_CameraFunctionLibrary.h"
#include "AndroidPermissionFunctionLibrary.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CoreDelegates.h"
#include "Misc/App.h"
#include "PICO_HMDFunctionLibrary.h"
#include "IOpenXRHMD.h"
#include "OpenXRCore.h"
#include "IXRTrackingSystem.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "JXPicoSceneSource.h"

namespace JXTrialPermissions
{
bool AwaitLensPermission(const UJXPicoSceneSource* Source);
}

namespace
{
using FCam=UPICOCameraFunctionLibrary;
bool LensFocused()
{
    bool Valid=false;
    const auto Worn=UHMDFunctionLibraryPICO::GetHMDWornStatePICO(Valid);
    return (!Valid || Worn!=EHMDWornState::NotWorn) && (!FApp::UseVRFocus() || FApp::HasVRFocus());
}
bool LensAllowed()
{
    return LensFocused() && UAndroidPermissionFunctionLibrary::CheckPermission(TEXT("android.permission.CAMERA"));
}
}

void UJXGravityCamera::Start()
{
    OpenAfter=0.; // One attempt per deadline, never one attempt per tick.
    const bool bSupported=FCam::IsCameraImageSupported();
    const bool bAllowed=LensAllowed();
    if (!bAllowed && bSupported && LensFocused())
    {
        auto* Instance=GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
        if (Instance && JXTrialPermissions::AwaitLensPermission(Instance->GetSubsystem<UJXPicoSceneSource>()))
        {
            // Only Sample() can retry. A closed selector never opens a device
            // in response to a late Android callback.
            OpenAfter=FPlatformTime::Seconds()+.65;
            return;
        }
    }
    if (!bAllowed || !bSupported)
    {
        UE_LOG(LogTemp,Display,TEXT("JX_LENS optical fallback permission=%d extension=%d"),bAllowed,bSupported);
        return;
    }
    ++Attempts;
    FPICOCameraPropertyFilter Filter;
    Filter.bFilterByFacing=Filter.bFilterByCameraType=true;
    Filter.Facing=EPICOCameraFacing::World;
    Filter.CameraType=EPICOCameraType::PassthroughColor;
    TArray<int64> IDs;
    if (!FCam::EnumerateAvailableCameras(Filter,IDs) || IDs.IsEmpty())
    {
        UE_LOG(LogTemp,Display,TEXT("JX_LENS no outward colour source"));
        return;
    }
    FPICOCameraSupportedResolutions Supported;
    // A failed device can remain busy across a rapid OpenXR session restart.
    // Only consider the same filtered outward colour cameras on retry.
    const int64 CameraId=IDs[(Attempts<=2 ? 0 : 1)%IDs.Num()];
    if (!FCam::GetSupportedResolutions(CameraId,Supported)) { RetryAfterFailure(); return; }
    int64 Best=MAX_int64;
    for (const FIntPoint& Size: Supported.Resolutions)
    {
        if (Size.X<=0 || Size.Y<=0) continue;
        int64 Cost=FMath::Abs(int64(Size.X)*Size.Y-640*480);
        if (Cost<Best) { Best=Cost; Config.Resolution=Size; }
    }
    if (Best==MAX_int64 || int64(Config.Resolution.X)*Config.Resolution.Y>2100000)
    {
        UE_LOG(LogTemp,Display,TEXT("JX_LENS no compact image format"));
        return;
    }
    UE_LOG(LogTemp,Display,TEXT("JX_LENS requesting %dx%d attempt=%d"),Config.Resolution.X,Config.Resolution.Y,Attempts);
    FLatentActionInfo Info(0,1,GET_FUNCTION_NAME_STRING_CHECKED(UJXGravityCamera,DeviceReady),this);
    bPending=true;
    bSuccess=false;
    FCam::CreateCameraDeviceAsync(this,CameraId,Info,bSuccess,Device);
}

void UJXGravityCamera::DeviceReady()
{
    bPending=false;
    if (!bWanted || !bSuccess || !Device.IsValid() || !LensAllowed()) { RetryAfterFailure(); return; }
    FLatentActionInfo Info(0,2,GET_FUNCTION_NAME_STRING_CHECKED(UJXGravityCamera,SessionReady),this);
    bPending=true;
    bSuccess=false;
    FCam::CreateCaptureSessionAsync(this,Device,Config,Info,bSuccess,Session);
}

void UJXGravityCamera::SessionReady()
{
    bPending=false;
    if (!bWanted || !bSuccess || !Session.IsValid() || !LensAllowed()) { RetryAfterFailure(); return; }
    bCalibrated=false;
    SensorPose=FTransform::Identity;
#if !UE_BUILD_SHIPPING
    ReportedProjections=0;
#endif
    Focal=FVector2D(.5,.5);
    Principal=FVector2D(.5,.5);
    FPICOCameraIntrinsics K;
    const FVector2D Size(Config.Resolution.X,Config.Resolution.Y);
    if (FCam::GetCameraIntrinsics(Session,K) && K.FocalLength.X>0 && K.FocalLength.Y>0)
    {
        // Some runtimes return calibration in the native sensor resolution
        // even for the small negotiated texture. Reject implausible UVs.
        FVector2D Sensor=Size;
        FVector2D Center=K.PrincipalPoint/Size;
        if (Center.X>.75 && Center.Y>.75) Sensor=K.PrincipalPoint*2.;
        Center=K.PrincipalPoint/Sensor;
        Principal=Center.X>.30 && Center.X<.70 && Center.Y>.30 && Center.Y<.70 ? Center : FVector2D(.5,.5);
        const FVector2D Ratio=K.FocalLength/Sensor;
        if (Ratio.X>.18 && Ratio.X<1. && Ratio.Y>.18 && Ratio.Y<1.)
        {
            Focal=Ratio;
            if (Center.X>.30 && Center.X<.70 && Center.Y>.30 && Center.Y<.70)
            {
                FPICOCameraExtrinsics External;
                if (FCam::GetCameraExtrinsics(Session,External) && External.Pose.IsValid() &&
                    External.Pose.GetLocation().Size()<30.)
                {
                    // An outward RGB camera can use optical axes (+Z forward,
                    // +Y down). OpenXR's conversion then points UE +X backwards.
                    // Validate the actual basis before trusting its orientation.
                    const FVector F=External.Pose.GetUnitAxis(EAxis::X);
                    const FVector U=External.Pose.GetUnitAxis(EAxis::Z);
                    const bool bAligned=F.X>.75 && U.Z>.75;
                    const bool bOptical=F.X<-.75 && U.Z<-.75;
                    if (bAligned || bOptical)
                    {
                        bCalibrated=true;
                        SensorPose=External.Pose;
                        if (bOptical)
                        {
                            // Flip local forward and up together, preserving right.
                            const FQuat OpticalToView(FVector::RightVector,UE_DOUBLE_PI);
                            SensorPose.SetRotation((SensorPose.GetRotation()*OpticalToView).GetNormalized());
                        }
                    }
                    // Do not stamp an uncalibrated frame over passthrough.
                    UE_LOG(LogTemp,Display,TEXT("JX_LENS basis forward=%.3f up=%.3f mode=%s"),
                        F.X,U.Z,bAligned?TEXT("pose"):(bOptical?TEXT("optical"):TEXT("head")));
                }
            }
        }
        UE_LOG(LogTemp,Display,TEXT("JX_LENS calibration fx=%.3f fy=%.3f cx=%.3f cy=%.3f uv=%.3f %.3f %.3f %.3f"),
            K.FocalLength.X,K.FocalLength.Y,K.PrincipalPoint.X,K.PrincipalPoint.Y,
            Focal.X,Focal.Y,Principal.X,Principal.Y);
    }
    bRunning=FCam::BeginCameraCapture(Session);
    if (!bRunning) { RetryAfterFailure(); return; }
    StartAt=FPlatformTime::Seconds();
    Texture=NewObject<UTextureRenderTarget2D>(this,NAME_None,RF_Transient);
    Texture->bAutoGenerateMips=false;
    Texture->InitCustomFormat(Config.Resolution.X,Config.Resolution.Y,PF_R8G8B8A8,true);
    Texture->UpdateResourceImmediate(true);
}

bool UJXGravityCamera::Sample(UMaterialInstanceDynamic& Material)
{
    if (!LensFocused()) { if (bWanted) Stop(); return false; }
    const double Now=FPlatformTime::Seconds();
    if (!bWanted && !bPending)
    {
        bWanted=true;
        Attempts=0;
        // FOCUSED can precede service availability on A9210. The analytic
        // lens remains interactive until a live texture is actually received.
        OpenAfter=Now+.65;
        FCoreDelegates::VRHeadsetRemovedFromHead.AddUObject(this,&UJXGravityCamera::Stop);
        FCoreDelegates::ApplicationWillDeactivateDelegate.AddUObject(this,&UJXGravityCamera::Stop);
        FCoreDelegates::ApplicationWillEnterBackgroundDelegate.AddUObject(this,&UJXGravityCamera::Stop);
    }
    if (!bPending && bWanted && OpenAfter>0. && Now>=OpenAfter) Start();
    if (!bRunning) return false;
    if (Now>=CheckAt)
    {
        if (!LensAllowed()) { Release(); return false; }
        CheckAt=Now+.5;
    }
    if (Now>=NextSample)
    {
        // Preserve fractional deadlines: 72 Hz must not round 30 Hz down to 24.
        NextSample=NextSample<Now-.030 ? Now+1./30. : NextSample+1./30.;
        FPICOCameraImageData Image;
        if (FCam::AcquireCameraImage(Session,Stamp,Image) && Image.CaptureTime!=Stamp)
        {
            Stamp=Image.CaptureTime;
            if (FCam::UpdateRenderTargetWithImageData(Texture,Image))
            {
                if (LastFrame==0.) UE_LOG(LogTemp,Display,TEXT("JX_LENS live %dx%d"),Image.Width,Image.Height);
                LocateFrame(Stamp.GetTicks());
                LastFrame=Now;
            }
        }
    }
    if (Now-FMath::Max(LastFrame,StartAt)>3.) { RetryAfterFailure(); return false; }
    const bool bLive=LastFrame>0. && Now-LastFrame<.18;
    if (bLive && Bound.Get()!=&Material)
    {
        Bound=&Material;
        Material.SetTextureParameterValue(TEXT("CameraTexture"),Texture);
    }
    const double Age=FrameAge+FMath::Max(0.,Now-LastFrame);
    float Feed=bLive && bCalibrated ? PoseConfidence*(1.f-float(FMath::SmoothStep(.085,.165,Age))) : 0.f;
    // Even a calibrated single RGB view cannot reveal disoccluded pixels.
    // Reduce camera coverage during rapid head movement instead of showing ghosts.
    auto* XR=GEngine ? GEngine->XRSystem.Get() : nullptr;
    FQuat Rotation;
    FVector Position;
    if (Feed>0.f && XR && XR->GetCurrentPose(IXRTrackingSystem::HMDDeviceId,Rotation,Position))
    {
        const double Angle=FMath::RadiansToDegrees(FrameHead.GetRotation().AngularDistance(Rotation));
        const double Distance=FVector::Distance(Position,FrameHead.GetLocation())/FMath::Max(1.f,XR->GetWorldToMetersScale());
        Feed*=float(1.-FMath::SmoothStep(4.,17.,Angle))*float(1.-FMath::SmoothStep(.025,.110,Distance));
    }
    else Feed=0.f;
    Material.SetScalarParameterValue(TEXT("Feed"),Feed);
    if (Feed<=.001f) return false;
    const auto Pack=[](const FVector& V){ return FLinearColor(V.X,V.Y,V.Z,0.f); };
    Material.SetVectorParameterValue(TEXT("LensOrigin"),Pack(FrameSensor.GetLocation()));
    const FVector Forward=FrameSensor.GetUnitAxis(EAxis::X);
    // Homogeneous pinhole projection, with the calibrated optical centre.
    Material.SetVectorParameterValue(TEXT("LensF"),Pack(Forward));
    Material.SetVectorParameterValue(TEXT("LensU"),Pack(Forward*Principal.X+FrameSensor.GetUnitAxis(EAxis::Y)*Focal.X));
    Material.SetVectorParameterValue(TEXT("LensV"),Pack(Forward*Principal.Y-FrameSensor.GetUnitAxis(EAxis::Z)*Focal.Y));
    return true;
}

void UJXGravityCamera::LocateFrame(int64 Timestamp)
{
    FrameAge=0.;
    PoseConfidence=0.f;
    auto* XR=GEngine ? GEngine->XRSystem.Get() : nullptr;
    IOpenXRHMD* HMD=XR ? XR->GetIOpenXRHMD() : nullptr;
    if (!XR || !HMD || !HMD->IsFocused() || !bCalibrated) return;
    const XrTime Display=HMD->GetDisplayTime();
    const XrSpace Head=HMD->GetTrackedDeviceSpace(IXRTrackingSystem::HMDDeviceId);
    const XrSpace Base=HMD->GetTrackingSpace();
    const double Units=XR->GetWorldToMetersScale();
    if (!Head || !Base || !(Units>0.)) return;
    // PICO_CameraFunctionLibrary stores raw XrTime nanoseconds in the
    // FTimespan tick field. It is already in the xrLocateSpace time base.
    const double Age=double(Display-Timestamp)*1.e-9;
    const bool Timed=Timestamp>0 && Display>0 && Age>=-.012 && Age<1.;
    XrSpaceLocation AtCapture{XR_TYPE_SPACE_LOCATION};
    const auto Flags=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|XR_SPACE_LOCATION_POSITION_VALID_BIT;
    const bool Located=Timed && XR_SUCCEEDED(xrLocateSpace(Head,Base,Timestamp,&AtCapture)) &&
        (AtCapture.locationFlags&Flags)==Flags;
    int32 Mode=0;
    if (Located)
    {
        FrameHead=ToFTransform(AtCapture.pose,float(Units));
        FrameAge=FMath::Max(0.,Age);
        PoseConfidence=1.f;
        Mode=1;
    }
    else
    {
        // A runtime which cannot locate past poses can still supply a
        // conservative, fixed acquisition pose. Never move a reused frame.
        FQuat Rotation;
        FVector Position;
        if (!XR->GetCurrentPose(IXRTrackingSystem::HMDDeviceId,Rotation,Position))return;
        FrameHead=FTransform(Rotation,Position);
        FrameAge=Timed ? FMath::Max(0.,Age) : .045;
        PoseConfidence=.45f;
    }
    FrameSensor=SensorPose*FrameHead*XR->GetTrackingToWorldTransform();
    if (!FrameHead.IsValid() || !FrameSensor.IsValid()) PoseConfidence=0.f;
    if (LastPoseMode!=Mode)
    {
        LastPoseMode=Mode;
        UE_LOG(LogTemp,Display,TEXT("JX_LENS frame timed=%d ageMs=%.1f sensorCm=%s"), Mode,FrameAge*1000.,*SensorPose.GetLocation().ToString());
    }
}

void UJXGravityCamera::BindOcclusion(UMaterialInstanceDynamic& Material) const
{
    auto* Instance=GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
    const auto* Source=Instance ? Instance->GetSubsystem<UJXPicoSceneSource>() : nullptr;
    auto* XR=GEngine ? GEngine->XRSystem.Get() : nullptr;
    const int32 Count=Source && XR && XR->HasValidTrackingPosition() ? FMath::Min(2,Source->GetLensOccluders().Num()) : 0;
    Material.SetScalarParameterValue(TEXT("NearCount"),float(Count));
    if (Count==0)return;
    const FTransform Origin=XR->GetTrackingToWorldTransform();
    const double Units=XR->GetWorldToMetersScale();
    const auto Pack=[](const FVector& V){ return FLinearColor(V.X,V.Y,V.Z,0.f); };
    for (int32 I=0;I<Count;++I)
    {
        const auto& S=Source->GetLensOccluders()[I];
        Material.SetVectorParameterValue(I?TEXT("Near1"):TEXT("Near0"),Pack(Origin.TransformPosition(S.CenterMeters*Units)));
        Material.SetVectorParameterValue(I?TEXT("Near1U"):TEXT("Near0U"),Pack(Origin.TransformVectorNoScale(S.AxisU)*(S.HalfWidthMeters*Units)));
        Material.SetVectorParameterValue(I?TEXT("Near1V"):TEXT("Near0V"),Pack(Origin.TransformVectorNoScale(S.AxisV)*(S.HalfHeightMeters*Units)));
    }
}

void UJXGravityCamera::Project(UMaterialInstanceDynamic& Material,int32 Index,const FVector& Center,const FVector& AxisX,const FVector& AxisY) const
{
    static const FName AxesU[]={TEXT("Gate0U"),TEXT("Gate1U"),TEXT("Gate2U"),TEXT("Gate3U"),TEXT("Gate4U"),TEXT("CoreUVU")};
    static const FName AxesV[]={TEXT("Gate0V"),TEXT("Gate1V"),TEXT("Gate2V"),TEXT("Gate3V"),TEXT("Gate4V"),TEXT("CoreUVV")};
    if (Index<0 || Index>=UE_ARRAY_COUNT(AxesU))return;
    Material.SetVectorParameterValue(AxesU[Index],FLinearColor(AxisX.X,AxisX.Y,AxisX.Z,0.f));
    Material.SetVectorParameterValue(AxesV[Index],FLinearColor(AxisY.X,AxisY.Y,AxisY.Z,0.f));
#if !UE_BUILD_SHIPPING
    const FVector Ray=FrameSensor.InverseTransformPositionNoScale(Center);
    const uint8 Bit=uint8(1u<<Index);
    if (Ray.X>1. && !(ReportedProjections&Bit) && Focal.X*AxisX.Size()/Ray.X>.01)
    {
        ReportedProjections|=Bit;
        UE_LOG(LogTemp,Display,TEXT("JX_LENS projection center=%.3f %.3f radius=%.4f feed=%.2f dial=%d depth=%.2f"),
            Principal.X+Focal.X*Ray.Y/Ray.X,Principal.Y-Focal.Y*Ray.Z/Ray.X,Focal.X*AxisX.Size()/Ray.X,
            Material.K2_GetScalarParameterValue(TEXT("Feed")),Index,Ray.X);
    }
#endif
}

void UJXGravityCamera::RetryAfterFailure()
{
    Release();
    if (!bWanted || bPending || Attempts>=4 || !LensAllowed()) return;
    const double Delay=Attempts==1 ? .75 : (Attempts==2 ? 1.5 : 3.);
    OpenAfter=FPlatformTime::Seconds()+Delay;
    UE_LOG(LogTemp,Display,TEXT("JX_LENS reconnect delay=%.2f"),Delay);
}

void UJXGravityCamera::Release()
{
    if (Bound.IsValid())
    {
        Bound->SetScalarParameterValue(TEXT("Feed"),0.f);
        Bound->SetTextureParameterValue(TEXT("CameraTexture"),nullptr);
    }
    Bound.Reset();
    const bool Ended=!Session.IsValid() || !bRunning || FCam::EndCameraCapture(Session);
    const bool Closed=!Session.IsValid() || FCam::DestroyCaptureSession(Session);
    const bool Freed=!Device.IsValid() || FCam::DestroyCameraDevice(Device);
    UE_LOG(LogTemp,Display,TEXT("JX_LENS released running=%d live=%d end=%d session=%d device=%d"),bRunning,LastFrame>0.,Ended,Closed,Freed);
    bRunning=false;
    Session={};
    Device={};
    Texture=nullptr;
    LastFrame=NextSample=CheckAt=0.;
    Stamp=FTimespan::Zero();
    PoseConfidence=0.f;
    LastPoseMode=-1;
}

void UJXGravityCamera::Stop()
{
    FCoreDelegates::VRHeadsetRemovedFromHead.RemoveAll(this);
    FCoreDelegates::ApplicationWillDeactivateDelegate.RemoveAll(this);
    FCoreDelegates::ApplicationWillEnterBackgroundDelegate.RemoveAll(this);
    bWanted=false;
    OpenAfter=0.;
    if (!bPending) Release();
}

void UJXGravityCamera::EndPlay(const EEndPlayReason::Type Reason)
{
    Stop();
    Super::EndPlay(Reason);
}
