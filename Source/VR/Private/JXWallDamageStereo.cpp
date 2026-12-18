#include "JXWallConcert.h"
#include "JXStereoCoverage.h"
#include "JXCityDamageFX.h"
#include "JXWallDamageLightning.h"
#include "JXWallDamagePrism.h"
#include "Engine/Canvas.h"
#include "CanvasTypes.h"
#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "IStereoLayers.h"
#include "IXRTrackingSystem.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Misc/PackageName.h"
#include "StereoRendering.h"
#include "UObject/ConstructorHelpers.h"

namespace JXStereoCoverage
{
// Cover both asymmetric eye frusta. Each eye clips the overlay at its own view edge.
bool GetQuad(IStereoRendering& Device, IXRTrackingSystem* Tracking, double Distance, FVector2D& Size, FVector& Center)
{
    FVector2D Min(UE_BIG_NUMBER, UE_BIG_NUMBER);
    FVector2D Max(-UE_BIG_NUMBER, -UE_BIG_NUMBER);
    for (const int32 Eye : {eSSE_LEFT_EYE, eSSE_RIGHT_EYE})
    {
        const FMatrix P = Device.GetStereoProjectionMatrix(Eye);
        if (!(P.M[0][0] > UE_SMALL_NUMBER && P.M[1][1] > UE_SMALL_NUMBER)) return false;
        FQuat EyeRotation = FQuat::Identity;
        FVector EyePosition = FVector::ZeroVector;
        if (Tracking && !Tracking->GetRelativeEyePose(IXRTrackingSystem::HMDDeviceId, Eye, EyeRotation, EyePosition))
        {
            EyeRotation = FQuat::Identity;
            EyePosition = FVector::ZeroVector;
        }
        for (const double X : {-1., 1.})
        {
            for (const double Y : {-1., 1.})
            {
                const FVector Ray = EyeRotation.RotateVector(FVector(1., (X - P.M[2][0]) / P.M[0][0],
                    (Y - P.M[2][1]) / P.M[1][1]));
                if (Ray.X <= UE_SMALL_NUMBER || EyePosition.X >= Distance) return false;
                const FVector PlanePoint = EyePosition + Ray * ((Distance - EyePosition.X) / Ray.X);
                Min.X = FMath::Min(Min.X, PlanePoint.Y);
                Min.Y = FMath::Min(Min.Y, PlanePoint.Z);
                Max.X = FMath::Max(Max.X, PlanePoint.Y);
                Max.Y = FMath::Max(Max.Y, PlanePoint.Z);
            }
        }
    }
    if (!(Max.X > Min.X && Max.Y > Min.Y)) return false;
    const FVector2D Mid = (Max + Min) * .5;
    // Include a small margin for compositor cropping and late head-pose correction.
    Size = (Max - Min) * 1.04;
    Center = FVector(Distance, Mid.X, Mid.Y);
    return !Size.ContainsNaN() && !Center.ContainsNaN();
}
}

AJXWallHUD::AJXWallHUD()
{
    static ConstructorHelpers::FObjectFinder<UTexture2D> Atlas(
        TEXT("/Game/BetweenWorlds/Art/ScreenDamage/T_HitPrismAtlas.T_HitPrismAtlas"));
    static ConstructorHelpers::FObjectFinder<UTexture2D> CityAtlas(
        TEXT("/Game/BetweenWorlds/Art/ScreenDamage/T_CityDamageSmokeAtlas.T_CityDamageSmokeAtlas"));
    DamagePrismAtlas = Atlas.Object;
    CityDamageSmokeAtlas = CityAtlas.Object;

    // Keep the flipbooks on the HUD, with a per-digit text fallback before art is imported.
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(CountdownAtlases); ++Index)
    {
        const FString Asset = FString::Printf(TEXT("T_JX_Countdown_%d"), Index + 1);
        const FString Package = TEXT("/Game/BetweenWorlds/UI/Countdown/") + Asset;
        if (FPackageName::DoesPackageExist(Package))
        {
            const FString Path = Package + TEXT(".") + Asset;
            CountdownAtlases[Index] = LoadObject<UTexture2D>(nullptr, *Path, nullptr, LOAD_Quiet | LOAD_NoWarn);
        }
    }
}

void AJXWallHUD::DrawDamageOverlay(UCanvas& TargetCanvas, FVector2D View, double Age, uint32 Seed, EJXDamageOverlay Style)
{
    const double Duration = Style == EJXDamageOverlay::CitySmoke ? JXCityDamageFX::Duration :
        Style == EJXDamageOverlay::Lightning ? JXWallDamageLightning::Duration : JXWallDamagePrism::Duration;
    if (Age < 0. || Age >= Duration) return;
    // Kismet's render-target canvas belongs to the world. Never nest two BeginDraw calls.
    if (bPaintingCues)
    {
        DeferredDamageAge=Age;
        DeferredDamageSeed=Seed;
        DeferredDamageStyle=Style;
        return;
    }
    if (!DrawStereoDamageOverlay(Age, Seed, Style))
        DrawDamageEffect(TargetCanvas, View, Age, Seed, Style, false);
}

bool AJXWallHUD::DrawDamageEffect(UCanvas& TargetCanvas, FVector2D View, double Age, uint32 Seed,
    EJXDamageOverlay Style, bool bWriteStraightAlpha) const
{
    if (Style == EJXDamageOverlay::Lightning)
    {
        if (!TargetCanvas.DefaultTexture || !TargetCanvas.DefaultTexture->GetResource()) return false;
        JXWallDamageLightning::Draw(TargetCanvas, View, Age, Seed, bWriteStraightAlpha);
        return true;
    }
    const FTexture* Prism = DamagePrismAtlas ? DamagePrismAtlas->GetResource() : nullptr;
    const FTexture* Smoke = CityDamageSmokeAtlas ? CityDamageSmokeAtlas->GetResource() : nullptr;
    if (Style == EJXDamageOverlay::CitySmoke && Smoke)
        return JXCityDamageFX::Draw(TargetCanvas, Prism, Smoke, View, Age, Seed, bWriteStraightAlpha);
    return JXWallDamagePrism::Draw(TargetCanvas, Prism, View, Age, Seed, bWriteStraightAlpha);
}

bool AJXWallHUD::DrawStereoDamageOverlay(double Age, uint32 Seed, EJXDamageOverlay Style)
{
    if (!GEngine || !GetWorld()) return false;
    const auto Device = GEngine->StereoRenderingDevice;
    if (!Device || !Device->IsStereoEnabled() || Device->GetDesiredNumberOfViews(true) < 2) return false;
    IStereoLayers* StereoLayers = Device->GetStereoLayers();
    if (!StereoLayers) return false;
    if (DamageStereoDevice.Pin() != Device)
    {
        ReleaseDamageStereoLayer();
        DamageStereoDevice = Device;
    }

    if (!bDamageStereoLayerVisible)
    {
        FVector2D QuadSize;
        FVector Center;
        const double Distance = 2. * GetWorld()->GetWorldSettings()->WorldToMeters;
        if (!JXStereoCoverage::GetQuad(*Device, GEngine->XRSystem.Get(), Distance, QuadSize, Center)) return false;
        if (!DamageOverlayTarget)
        {
            constexpr double LongSide = 1024.;
            const FVector2D Resolution = QuadSize * (LongSide / FMath::Max(QuadSize.X, QuadSize.Y));
            DamageOverlayTarget = UKismetRenderingLibrary::CreateRenderTarget2D(this,
                FMath::Max(1, FMath::RoundToInt(Resolution.X)), FMath::Max(1, FMath::RoundToInt(Resolution.Y)),
                RTF_RGBA8, FLinearColor::Transparent);
        }
        if (!DamageOverlayTarget || !DamageOverlayTarget->GetResource()) return false;

        IStereoLayers::FLayerDesc Desc;
        Desc.PositionType = IStereoLayers::FaceLocked;
        Desc.Transform.SetLocation(Center);
        Desc.QuadSize = QuadSize;
        Desc.Priority = 30;
        Desc.Flags = IStereoLayers::LAYER_FLAG_TEX_CONTINUOUS_UPDATE;
        // One texture selects XR_EYE_VISIBILITY_BOTH with the same seeded placement in both eyes.
        Desc.TextureObj = DamageOverlayTarget.Get();
        if (DamageStereoLayerId) StereoLayers->SetLayerDesc(DamageStereoLayerId, Desc);
        else DamageStereoLayerId = StereoLayers->CreateLayer(Desc);
        if (!DamageStereoLayerId) return false;
        bDamageStereoLayerVisible = true;
    }

    UCanvas* TargetCanvas = nullptr;
    FVector2D PixelSize;
    FDrawToRenderTargetContext Context;
    UKismetRenderingLibrary::ClearRenderTarget2D(this, DamageOverlayTarget, FLinearColor::Transparent);
    UKismetRenderingLibrary::BeginDrawCanvasToRenderTarget(this, DamageOverlayTarget, TargetCanvas, PixelSize, Context);
    if (!TargetCanvas) return false;
#if PLATFORM_ANDROID
    // Same immutable texture/triangle payload as the cue layer. Resolve once per overlay.
    FCanvas* Immediate=TargetCanvas->Canvas;
    FCanvas Batched(DamageOverlayTarget->GameThread_GetRenderTargetResource(),nullptr,GetWorld(),
        GetWorld()->GetFeatureLevel(),FCanvas::CDM_DeferDrawing);
    TargetCanvas->Canvas=&Batched;
#endif
    bDrewStereoDamageOverlay = DrawDamageEffect(*TargetCanvas, PixelSize, Age, Seed, Style, true);
#if PLATFORM_ANDROID
    Batched.Flush_GameThread();
    TargetCanvas->Canvas=Immediate;
#endif
    UKismetRenderingLibrary::EndDrawCanvasToRenderTarget(this, Context);
    return bDrewStereoDamageOverlay;
}

void AJXWallHUD::HideStereoDamageOverlay()
{
    if (!bDamageStereoLayerVisible) return;
    if (const auto Device = DamageStereoDevice.Pin())
    {
        if (IStereoLayers* StereoLayers = Device->GetStereoLayers())
        {
            IStereoLayers::FLayerDesc Desc;
            if (StereoLayers->GetLayerDesc(DamageStereoLayerId, Desc))
            {
                Desc.Flags |= IStereoLayers::LAYER_FLAG_HIDDEN;
                StereoLayers->SetLayerDesc(DamageStereoLayerId, Desc);
            }
            else DamageStereoLayerId = 0;
        }
    }
    bDamageStereoLayerVisible = false;
}

void AJXWallHUD::ReleaseDamageStereoLayer()
{
    if (DamageStereoLayerId)
        if (const auto Device = DamageStereoDevice.Pin())
            if (IStereoLayers* StereoLayers = Device->GetStereoLayers()) StereoLayers->DestroyLayer(DamageStereoLayerId);
    DamageStereoDevice.Reset();
    DamageStereoLayerId = 0;
    bDamageStereoLayerVisible = false;
}

bool AJXWallHUD::PaintCueLayer(AJXWallConcert& Concert)
{
    if (!GEngine || !GetWorld()) return false;
    const auto Device=GEngine->StereoRenderingDevice;
    if (!Device || !Device->IsStereoEnabled() || Device->GetDesiredNumberOfViews(true)<2) return false;
    IStereoLayers* CueLayers=Device->GetStereoLayers();
    if (!CueLayers) return false;
    if (CueDevice.Pin()!=Device)
    {
        HideCueLayer(true);
        CueDevice=Device;
    }
    // Both eyes sample one face-locked texture. A second HUD pass must
    // neither clear that texture nor advance the cue queue a second time.
    if(CueId && LastCueFrame==GFrameCounter)
    {
        bDrewStereoDamageOverlay=bDamageStereoLayerVisible;
        return true;
    }
    if (!CueTarget)
        CueTarget=UKismetRenderingLibrary::CreateRenderTarget2D(this,1024,1024,RTF_RGBA8,FLinearColor::Transparent);
    if (!CueTarget || !CueTarget->GetResource()) return false;
    if (!CueId)
    {
        // A single square in head space, independent of the packing of the two viewports.
        const double Depth=1.8*GetWorld()->GetWorldSettings()->WorldToMeters;
        IStereoLayers::FLayerDesc Desc;
        Desc.PositionType=IStereoLayers::FaceLocked;
        Desc.Transform.SetLocation(FVector(Depth,0.,0.));
        Desc.QuadSize=FVector2D(Depth*CuePlaneSpan,Depth*CuePlaneSpan);
        Desc.Priority=31;
        Desc.Flags=IStereoLayers::LAYER_FLAG_TEX_CONTINUOUS_UPDATE;
        Desc.TextureObj=CueTarget.Get();
        CueId=CueLayers->CreateLayer(Desc);
        if (!CueId) return false;
    }
    UCanvas* Target=nullptr;
    FVector2D Size;
    FDrawToRenderTargetContext Context;
    UKismetRenderingLibrary::ClearRenderTarget2D(this,CueTarget,FLinearColor::Transparent);
    UKismetRenderingLibrary::BeginDrawCanvasToRenderTarget(this,CueTarget,Target,Size,Context);
    if (!Target) return false;
    UCanvas* Original=Canvas.Get();
#if PLATFORM_ANDROID
    // The Kismet helper uses immediate mode to allow material mutations
    // between draws. Cues use immutable glyphs and triangles. Submit them
    // together and restore the helper's original canvas for target resolve.
    FCanvas* Immediate=Target->Canvas;
    FCanvas Batched(CueTarget->GameThread_GetRenderTargetResource(),nullptr,GetWorld(),
        GetWorld()->GetFeatureLevel(),FCanvas::CDM_DeferDrawing);
    Target->Canvas=&Batched;
#endif
    Canvas=Target;
    DeferredDamageAge=-1.;
    bPaintingCues=true;
    Concert.Draw(*this,Size.X,Size.Y);
    bPaintingCues=false;
    Canvas=Original;
#if PLATFORM_ANDROID
    Batched.Flush_GameThread();
    Target->Canvas=Immediate;
#endif
    UKismetRenderingLibrary::EndDrawCanvasToRenderTarget(this,Context);
    LastCueFrame=GFrameCounter;
    if (DeferredDamageAge>=0.)
        DrawStereoDamageOverlay(DeferredDamageAge,DeferredDamageSeed,DeferredDamageStyle);
    return true;
}

void AJXWallHUD::HideCueLayer(bool bRelease)
{
    if (CueId)
        if (const auto Device=CueDevice.Pin())
            if (IStereoLayers* CueLayers=Device->GetStereoLayers()) CueLayers->DestroyLayer(CueId);
    CueId=0;
    LastCueFrame=MAX_uint64;
    if (bRelease)
    {
        CueDevice.Reset();
        CueTarget=nullptr;
    }
}

void AJXWallHUD::PostRender()
{
    // AHUD skips DrawHUD when disabled or when its debug view takes over.
    if (!bShowHUD || bShowDebugInfo || !Canvas)
    {
        HideStereoDamageOverlay();
        HideCueLayer(false);
        ReleaseOpeningStereo();
    }
    Super::PostRender();
}

void AJXWallHUD::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    ReleaseDamageStereoLayer();
    HideCueLayer(true);
    ReleaseOpeningStereo();
    Super::EndPlay(EndPlayReason);
}
