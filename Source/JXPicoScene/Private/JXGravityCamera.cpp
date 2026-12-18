#include "JXGravityCamera.h"
#include "PICO_CameraFunctionLibrary.h"
#include "AndroidPermissionFunctionLibrary.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CoreDelegates.h"
#include "Misc/App.h"

namespace
{
using FCam=UPICOCameraFunctionLibrary;
bool LensAllowed()
{
    return UAndroidPermissionFunctionLibrary::CheckPermission(TEXT("android.permission.CAMERA"));
}
}

void UJXGravityCamera::Start()
{
    bWanted=true;
    FCoreDelegates::ApplicationWillEnterBackgroundDelegate.AddUObject(this,&UJXGravityCamera::Stop);
    if (!LensAllowed() || !FCam::IsCameraImageSupported())
    {
        UE_LOG(LogTemp,Display,TEXT("JX_LENS optical fallback permission=%d extension=%d"),LensAllowed(),FCam::IsCameraImageSupported());
        return;
    }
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
    if (!FCam::GetSupportedResolutions(IDs[0],Supported)) return;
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
    UE_LOG(LogTemp,Display,TEXT("JX_LENS requesting %dx%d"),Config.Resolution.X,Config.Resolution.Y);
    FLatentActionInfo Info(0,1,GET_FUNCTION_NAME_STRING_CHECKED(UJXGravityCamera,DeviceReady),this);
    bPending=true;
    FCam::CreateCameraDeviceAsync(this,IDs[0],Info,bSuccess,Device);
}

void UJXGravityCamera::DeviceReady()
{
    bPending=false;
    if (!bWanted || !bSuccess || !Device.IsValid() || !LensAllowed()) { Release(); return; }
    FLatentActionInfo Info(0,2,GET_FUNCTION_NAME_STRING_CHECKED(UJXGravityCamera,SessionReady),this);
    bPending=true;
    FCam::CreateCaptureSessionAsync(this,Device,Config,Info,bSuccess,Session);
}

void UJXGravityCamera::SessionReady()
{
    bPending=false;
    if (!bWanted || !bSuccess || !Session.IsValid() || !LensAllowed()) { Release(); return; }
    CalibrationWeight=.48f;
    SensorPose=FTransform::Identity;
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
                CalibrationWeight=1.f;
                FPICOCameraExtrinsics External;
                if (FCam::GetCameraExtrinsics(Session,External) && External.Pose.IsValid() &&
                    External.Pose.GetLocation().Size()<30.) SensorPose=External.Pose;
            }
        }
        UE_LOG(LogTemp,Display,TEXT("JX_LENS calibration fx=%.3f fy=%.3f cx=%.3f cy=%.3f uv=%.3f %.3f %.3f %.3f"),
            K.FocalLength.X,K.FocalLength.Y,K.PrincipalPoint.X,K.PrincipalPoint.Y,
            Focal.X,Focal.Y,Principal.X,Principal.Y);
    }
    bRunning=FCam::BeginCameraCapture(Session);
    if (!bRunning) { Release(); return; }
    StartAt=FPlatformTime::Seconds();
    Texture=NewObject<UTextureRenderTarget2D>(this,NAME_None,RF_Transient);
    Texture->bAutoGenerateMips=false;
    Texture->InitCustomFormat(Config.Resolution.X,Config.Resolution.Y,PF_R8G8B8A8,true);
    Texture->UpdateResourceImmediate(true);
}

bool UJXGravityCamera::Sample(UMaterialInstanceDynamic& Material)
{
    if (FApp::UseVRFocus() && !FApp::HasVRFocus()) { if (bWanted) Stop(); return false; }
    if (!bWanted && !bPending) Start();
    if (!bRunning) return false;
    const double Now=FPlatformTime::Seconds();
    if (Now>=CheckAt)
    {
        if (!LensAllowed()) { Release(); return false; }
        CheckAt=Now+.5;
    }
    if (Now>=NextSample)
    {
        NextSample=Now+1./31.;
        FPICOCameraImageData Image;
        if (FCam::AcquireCameraImage(Session,Stamp,Image) && Image.CaptureTime!=Stamp)
        {
            Stamp=Image.CaptureTime;
            if (FCam::UpdateRenderTargetWithImageData(Texture,Image))
            {
                if (LastFrame==0.) UE_LOG(LogTemp,Display,TEXT("JX_LENS live %dx%d"),Image.Width,Image.Height);
                LastFrame=Now;
            }
        }
    }
    if (Now-FMath::Max(LastFrame,StartAt)>3.) { Release(); return false; }
    const bool bLive=LastFrame>0. && Now-LastFrame<.18;
    if (bLive && Bound.Get()!=&Material)
    {
        Bound=&Material;
        Material.SetTextureParameterValue(TEXT("CameraTexture"),Texture);
        Material.SetScalarParameterValue(TEXT("Aspect"),Focal.Y/Focal.X);
    }
    Material.SetScalarParameterValue(TEXT("Feed"),bLive?CalibrationWeight:0.f);
    return bLive;
}

void UJXGravityCamera::Project(UMaterialInstanceDynamic& Material,int32 Index,const FVector& EyeRay,double Radius) const
{
    static const FName Names[]={TEXT("Gate0"),TEXT("Gate1"),TEXT("Gate2"),TEXT("Gate3"),TEXT("Gate4"),TEXT("CoreUV")};
    if (Index<0 || Index>=UE_ARRAY_COUNT(Names)) return;
    const FVector Ray=SensorPose.InverseTransformPositionNoScale(EyeRay);
    const double Depth=FMath::Max(1.,Ray.X);
#if !UE_BUILD_SHIPPING
    static bool bReported=false;
    if (!bReported && Index==5)
    {
        bReported=true;
        UE_LOG(LogTemp,Display,TEXT("JX_LENS projection center=%.3f %.3f radius=%.4f feed=%.2f"),
            Principal.X+Focal.X*Ray.Y/Depth,Principal.Y-Focal.Y*Ray.Z/Depth,Focal.X*Radius/Depth,
            Material.K2_GetScalarParameterValue(TEXT("Feed")));
    }
#endif
    Material.SetVectorParameterValue(Names[Index],FLinearColor(Principal.X+Focal.X*Ray.Y/Depth,
        Principal.Y-Focal.Y*Ray.Z/Depth,Focal.X*Radius/Depth,1.f));
}

void UJXGravityCamera::Release()
{
    if (Bound.IsValid())
    {
        Bound->SetScalarParameterValue(TEXT("Feed"),0.f);
        Bound->SetTextureParameterValue(TEXT("CameraTexture"),nullptr);
    }
    Bound.Reset();
    if (Session.IsValid())
    {
        if (bRunning) FCam::EndCameraCapture(Session);
        FCam::DestroyCaptureSession(Session);
    }
    if (Device.IsValid()) FCam::DestroyCameraDevice(Device);
    UE_LOG(LogTemp,Display,TEXT("JX_LENS released running=%d live=%d"),bRunning,LastFrame>0.);
    bRunning=false;
    Session={};
    Device={};
    Texture=nullptr;
    LastFrame=NextSample=CheckAt=0.;
    Stamp=FTimespan::Zero();
}

void UJXGravityCamera::Stop()
{
    FCoreDelegates::ApplicationWillEnterBackgroundDelegate.RemoveAll(this);
    bWanted=false;
    if (!bPending) Release();
}

void UJXGravityCamera::EndPlay(const EEndPlayReason::Type Reason)
{
    Stop();
    Super::EndPlay(Reason);
}
