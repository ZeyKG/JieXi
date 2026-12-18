#include "JXWallConcert.h"
#include "JXTitleTouch.h"
#include "JXStereoCoverage.h"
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
    const double D = 4. * GetWorld()->GetWorldSettings()->WorldToMeters;
    const FVector Center(D,0.,0.);
    const FVector2D SizeCm=Touch ? Touch->QuadSize() : JXStereoCoverage::CinemaSize(D);
    const FTransform Board = Touch ? Touch->Board : FTransform(Center);
    if (!OpeningTarget)
    {
        constexpr int32 TexelsPerCm = 16;
        const double LongSide=PLATFORM_ANDROID ? 1280. : 1536.;
        const FVector2D Resolution=SizeCm*(LongSide/FMath::Max(SizeCm.X,SizeCm.Y));
        OpeningTarget = UKismetRenderingLibrary::CreateRenderTarget2D(this,
            Touch ? int32(FJXTitleTouch::WidthCm * TexelsPerCm) : FMath::RoundToInt(Resolution.X),
            Touch ? int32(FJXTitleTouch::HeightCm * TexelsPerCm) : FMath::RoundToInt(Resolution.Y),
            RTF_RGBA8, FLinearColor::Black);
        if(!Touch) UE_LOG(LogTemp,Display,TEXT("JX_FILM cinema quad=%s depth=%.1f target=%s"),
            *SizeCm.ToString(),D,*Resolution.ToString());
    }
    if (!OpeningTarget || !OpeningTarget->GetResource()) return false;
    UCanvas* Target = nullptr;
    FVector2D Size;
    FDrawToRenderTargetContext Context;
    UKismetRenderingLibrary::ClearRenderTarget2D(this, OpeningTarget, FLinearColor::Black);
    UKismetRenderingLibrary::BeginDrawCanvasToRenderTarget(this, OpeningTarget, Target, Size, Context);
    if (!Target) return false;
    Paint(*Target, Size);
    UKismetRenderingLibrary::EndDrawCanvasToRenderTarget(this, Context);

    IStereoLayers::FLayerDesc Desc;
    if (OpeningLayerId && !StereoLayers->GetLayerDesc(OpeningLayerId, Desc)) OpeningLayerId = 0;
    if (!OpeningLayerId || !Desc.Transform.Equals(Board,.05) || !Desc.QuadSize.Equals(SizeCm,.05))
    {
        Desc.PositionType = Touch ? IStereoLayers::TrackerLocked : IStereoLayers::FaceLocked;
        Desc.Transform = Board;
        Desc.QuadSize = SizeCm;
        Desc.Priority = 32;
        Desc.Flags = IStereoLayers::LAYER_FLAG_TEX_CONTINUOUS_UPDATE | IStereoLayers::LAYER_FLAG_TEX_NO_ALPHA_CHANNEL;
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
