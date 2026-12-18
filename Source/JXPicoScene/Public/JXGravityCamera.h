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
    void Project(UMaterialInstanceDynamic& Material,int32 Index,const FVector& Ray,double Radius) const;
    void Stop();
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
private:
    UFUNCTION() void DeviceReady();
    UFUNCTION() void SessionReady();
    void Start();
    void Release();
    UPROPERTY(Transient) TObjectPtr<class UTextureRenderTarget2D> Texture;
    TWeakObjectPtr<UMaterialInstanceDynamic> Bound;
    FPICOCameraCaptureConfig Config;
    FPICOCameraDeviceHandle Device;
    FPICOCameraCaptureSessionHandle Session;
    FTransform SensorPose=FTransform::Identity;
    float CalibrationWeight=.48f;
    FVector2D Principal{.5,.5}, Focal{.5,.667};
    FTimespan Stamp=FTimespan::Zero();
    bool bWanted=false,bPending=false,bSuccess=false,bRunning=false;
    double LastFrame=0.,NextSample=0.,CheckAt=0.,StartAt=0.;
};
