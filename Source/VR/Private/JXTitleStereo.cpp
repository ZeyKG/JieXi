#include "JXWallConcert.h"
#include "JXOpenXR.h"
#include "JXTitleTouch.h"
#include "IXRTrackingSystem.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/TextureRenderTarget2D.h"
#include "GameFramework/WorldSettings.h"
#include "IStereoLayers.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "StereoRendering.h"

bool AJXWallHUD::DrawOpeningStereo(const FJXTitleTouch* Touch, TFunctionRef<void(UCanvas&, FVector2D)> Paint)
{
    if (!GEngine || (Touch && !Touch->bLocated)) return false;
    const auto Device = GEngine->StereoRenderingDevice;
    if (!Device || !Device->IsStereoEnabled()) return false;
    IStereoLayers* StereoLayers = Device->GetStereoLayers();
    if (!StereoLayers) return false;
    if (OpeningDevice.Pin() != Device)
    {
        ReleaseOpeningStereo();
        OpeningDevice = Device;
    }
    // Only lift the combined film and subtitle strip. Interactive titles
    // use their own tracked board, including their original touch plane.
    const double D = 1.8 * GetWorld()->GetWorldSettings()->WorldToMeters;
    const FVector Lift(0.,0.,D*.16);
    const FVector2D SizeCm=Touch ? Touch->QuadSize() : FVector2D(D*1.92,D*.96);
    FTransform Board=Touch ? Touch->Board : FTransform(FVector(D,0.,0.)+Lift);
    IStereoLayers::FLayerDesc Desc;
    if (OpeningLayerId && !StereoLayers->GetLayerDesc(OpeningLayerId, Desc)) OpeningLayerId=0;
    bool bTracked=Touch!=nullptr;
    if(!Touch)
    {
        IXRTrackingSystem* XR=GEngine->XRSystem.Get();
        FVector Eye;
        FQuat Head;
        if(XR && XR->IsHeadTrackingAllowedForWorld(*GetWorld()) &&
            XR->IsTracking(IXRTrackingSystem::HMDDeviceId) &&
            XR->GetCurrentPose(IXRTrackingSystem::HMDDeviceId,Head,Eye) &&
            Head.IsNormalized() && !Head.ContainsNaN() && !Eye.ContainsNaN())
        {
            // Keep the screen still during normal head turns. Rebase at a
            // large room-scale translation or after resetting the origin.
            const FQuat Yaw=FRotator(0.,Head.Rotator().Yaw,0.).Quaternion();
            Board=FTransform(Yaw,Eye+Yaw.GetForwardVector()*D+Lift);
            if(OpeningLayerId && Desc.PositionType==IStereoLayers::TrackerLocked &&
                Desc.QuadSize.Equals(SizeCm,.05) &&
                (Desc.Transform.InverseTransformPositionNoScale(Eye)+FVector(D,0,0)+Lift).Size()<D*.30)
                Board=Desc.Transform;
            bTracked=true;
        }
    }
    if (!OpeningTarget)
    {
        // Keep the original 8:5 title texture independent of physical size.
        const double LongSide=PLATFORM_ANDROID ? 1280. : 1920.;
        const FVector2D Resolution=SizeCm*(LongSide/FMath::Max(SizeCm.X,SizeCm.Y));
        OpeningTarget = UKismetRenderingLibrary::CreateRenderTarget2D(this,
            Touch ? 1536 : FMath::RoundToInt(Resolution.X),
            Touch ? 960 : FMath::RoundToInt(Resolution.Y),
            RTF_RGBA8, FLinearColor::Transparent);
        if(!Touch) UE_LOG(LogTemp,Display,TEXT("JX_FILM transparent board=%s depth=%.1f lift=%.1f target=%s"),
            *SizeCm.ToString(),D,Lift.Z,*Resolution.ToString());
    }
    if (!OpeningTarget || !OpeningTarget->GetResource()) return false;
    UCanvas* Target = nullptr;
    FVector2D Size;
    FDrawToRenderTargetContext Context;
    UKismetRenderingLibrary::ClearRenderTarget2D(this, OpeningTarget, FLinearColor::Transparent);
    UKismetRenderingLibrary::BeginDrawCanvasToRenderTarget(this, OpeningTarget, Target, Size, Context);
    if (!Target) return false;
    Paint(*Target, Size);
    UKismetRenderingLibrary::EndDrawCanvasToRenderTarget(this, Context);

    const auto Lock=bTracked ? IStereoLayers::TrackerLocked : IStereoLayers::FaceLocked;
    // OpenXR inserts passthrough below all layers. Keep the movie above it
    // but behind the real-space wrist controls drawn in the UE projection.
    // An opaque projection (no passthrough) still needs the original overlay.
    const int32 BoardPriority=PLATFORM_ANDROID && JXOpenXR::HasPassthrough() ? -1 : 32;
    if (!OpeningLayerId || Desc.Priority!=BoardPriority || Desc.PositionType!=Lock ||
        !Desc.Transform.Equals(Board,.05) || !Desc.QuadSize.Equals(SizeCm,.05))
    {
        Desc.PositionType = Lock;
        Desc.Transform = Board;
        Desc.QuadSize = SizeCm;
        Desc.Priority = BoardPriority;
        Desc.Flags = IStereoLayers::LAYER_FLAG_TEX_CONTINUOUS_UPDATE;
        Desc.TextureObj = OpeningTarget.Get();
        if (OpeningLayerId) StereoLayers->SetLayerDesc(OpeningLayerId, Desc);
        else OpeningLayerId = StereoLayers->CreateLayer(Desc);
    }
    return OpeningLayerId != 0;
}

void AJXWallHUD::ReleaseOpeningStereo()
{
    if (OpeningLayerId)
    {
        if (const auto Device = OpeningDevice.Pin())
            if (IStereoLayers* StereoLayers = Device->GetStereoLayers()) StereoLayers->DestroyLayer(OpeningLayerId);
        OpeningLayerId = 0;
    }
    OpeningDevice.Reset();
    OpeningTarget = nullptr;
}
