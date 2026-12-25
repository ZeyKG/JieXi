#pragma once
#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "PICO_CameraFunctionLibrary.h"
#include "JXGravityCamera.generated.h"

// Optional, volatile colour input for the hub only. Never prompts or writes frames.
UCLASS(Transient)
class JXPICOSCENE_API UJXGravityCamera : public UActorComponent
{
    GENERATED_BODY()
public:
    bool Sample(class UMaterialInstanceDynamic& Material);
    void Project(UMaterialInstanceDynamic& Material,int32 Index,const FVector& Center,const FVector& AxisX,const FVector& AxisY) const;
    void BindOcclusion(UMaterialInstanceDynamic& Material) const;
    void Stop();
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
private:
    UFUNCTION() void DeviceReady();
    UFUNCTION() void SessionReady();
    void Start();
    void Release();
    void RetryAfterFailure();
    double OpenAfter=0.;
    int32 Attempts=0;
    UPROPERTY(Transient) TObjectPtr<class UTextureRenderTarget2D> Texture;
    TWeakObjectPtr<UMaterialInstanceDynamic> Bound;
    FPICOCameraCaptureConfig Config;
    FPICOCameraDeviceHandle Device;
    FPICOCameraCaptureSessionHandle Session;
    FTransform SensorPose=FTransform::Identity;
#if !UE_BUILD_SHIPPING
    mutable uint8 ReportedProjections=0;
#endif
    bool bCalibrated=false;
    FTransform FrameHead=FTransform::Identity;
    FTransform FrameSensor=FTransform::Identity;
    double FrameAge=0.;
    float PoseConfidence=0.f;
    int32 LastPoseMode=-1;
    void LocateFrame(int64 Timestamp);
    FVector2D Principal{.5,.5}, Focal{.5,.667};
    FTimespan Stamp=FTimespan::Zero();
    bool bWanted=false,bPending=false,bSuccess=false,bRunning=false;
    double LastFrame=0.,NextSample=0.,CheckAt=0.,StartAt=0.;
};
