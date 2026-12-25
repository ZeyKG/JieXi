#include "JXWallConcert.h"
#include "JXHandWindow.h"
#include "JXChartTouch.h"
#include "JXWallCueLayout.h"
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
#include "Materials/MaterialInstanceDynamic.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "ProceduralMeshComponent.h"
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
    // Resolve the canvas' premultiplied glyphs on an unlit, depth-tested
    // surface. The material leaves all unused texels completely transparent.
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Spatial(
        TEXT("/Game/BetweenWorlds/UI/BetweenWorlds/M_JXSpatialCue.M_JXSpatialCue"));
    CueMaterial=Spatial.Object;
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
    UKismetRenderingLibrary::BeginDrawCanvasToRenderTarget(this, DamageOverlayTarget, TargetCanvas, PixelSize, Context);
    if (!TargetCanvas) return false;
    // The overlay target was created with a transparent clear binding. As on
    // the cue layer, use its load-op clear rather than a separate clear quad
    // and a transition to SRV just before the canvas draws to it.
    TargetCanvas->Canvas->Clear(FLinearColor::Transparent);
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

bool AJXWallHUD::GetChartBoard(FTransform& Out) const
{
    if(!IsValid(CueSurface) || !CueSurface->IsVisible() || !CueTarget ||
        CueTarget->SizeX!=FJXChartTouch::Width || CueDepth<=0.)return false;
    Out=CueSurface->GetComponentTransform();
    return true;
}

bool AJXWallHUD::UpdateCueSurface(AJXWallConcert& Concert)
{
    // Only the chart editor is a world board. A depth-tested mesh can pass
    // straight through a lunging enemy and hide the timing rings.
    if(!Concert.IsChartAuthoring() || !CueMaterial) return false;
    if(!IsValid(CueSurface) || CueSurface->GetOwner()!=&Concert)
    {
        if(IsValid(CueSurface)) CueSurface->DestroyComponent();
        UMaterialInstanceDynamic* Ink=UMaterialInstanceDynamic::Create(CueMaterial,&Concert);
        if(!Ink) return false;
        Ink->SetTextureParameterValue(TEXT("SlateUI"),CueTarget);
        Ink->SetVectorParameterValue(TEXT("TintColorAndOpacity"),FLinearColor::White);
        Ink->SetScalarParameterValue(TEXT("OpacityFromTexture"),1.f);
        CueSurface=NewObject<UProceduralMeshComponent>(&Concert,NAME_None,RF_Transient);
        CueSurface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        CueSurface->SetGenerateOverlapEvents(false);
        CueSurface->SetCanEverAffectNavigation(false);
        CueSurface->SetCastShadow(false);
        CueSurface->SetTranslucentSortPriority(200);
        CueSurface->SetMaterial(0,Ink);
        TArray<FVector> Points;
        TArray<FVector2D> UV;
        TArray<int32> Faces;
        const double Half=FJXChartTouch::Cm*.5;
        for(double V:{0.,1.})for(double U:{0.,1.})
        {
            UV.Emplace(U,V);
            Points.Emplace(0.,(2.*U-1.)*Half,(1.-2.*V)*Half*9./16.);
        }
        Faces.Append({0,1,2,2,1,3});
        CueSurface->CreateMeshSection(0,Points,Faces,{},UV,{},{},false);
        CueSurface->RegisterComponent();
    }
    const FVector Center=CueFrame.TransformPosition(FVector(CueDepth,0.,0.));
    CueSurface->SetWorldTransform(FTransform(CueFrame.GetRotation(),Center,
        FVector(CueDepth/JXPanelTouch::PanelDepthCm)));
    if(!CueSurface->IsVisible()) CueSurface->SetVisibility(true);
    return true;
}

bool AJXWallHUD::PaintCueLayer(AJXWallConcert& Concert)
{
    if (!GEngine || !GetWorld() || !PlayerOwner) return false;
    const auto Device=GEngine->StereoRenderingDevice;
    const bool bStereo=Device && Device->IsStereoEnabled() && Device->GetDesiredNumberOfViews(true)>=2;
    const bool bChart=Concert.IsChartAuthoring();
    // For flat displays DrawHUD uses the original viewport canvas, including
    // during PIE. Its projection follows the actual view rect and camera FOV.
    if(!bStereo && !bChart) return false;
    if(bChart && bStereo && !FApp::HasVRFocus()){HideCueLayer(false);return true;}
#if WITH_EDITOR
    static const bool bPreview=FParse::Param(FCommandLine::Get(),TEXT("JXSpatialHUDPreview"));
    if(!bStereo && !bPreview) return false;
#else
    if(!bStereo) return false;
#endif
    const int32 Height=bChart?FJXChartTouch::Height:1024;
    const int32 Width=bChart?FJXChartTouch::Width:1280;
    if(CueDevice.Pin()!=Device || (CueTarget && CueTarget->SizeX!=Width))
    {
        HideCueLayer(true);
        CueDevice=Device;
    }
    // Both eyes share the same cue texture. Never advance judgement twice.
    if(LastCueFrame==GFrameCounter)
    {
        bDrewStereoDamageOverlay=bDamageStereoLayerVisible;
        return true;
    }
    if (!CueTarget)
        CueTarget=UKismetRenderingLibrary::CreateRenderTarget2D(this,Width,Height,RTF_RGBA8,FLinearColor::Transparent);
    if (!CueTarget || !CueTarget->GetResource()) return false;
    const bool bEntering=CueDepth<=0.;
    if (bChart)
    {
        if (bEntering)
        {
            FVector Eye;
            FRotator Look;
            PlayerOwner->GetPlayerViewPoint(Eye,Look);
            if(Eye.ContainsNaN() || Look.ContainsNaN()) return false;
            CueDepth=JXPanelTouch::PanelDepthCm*.01*GetWorld()->GetWorldSettings()->WorldToMeters;
            const auto* Front=Concert.RoundFront();
            CueFrame=Front?*Front:FTransform(JXPanelTouch::Facing(Look.Vector()).Rotation(),Eye);
        }
        if(!UpdateCueSurface(Concert)) return false;
    }
    else if(!CueLayerId)
    {
        // Only the compositor quad follows the head. ProjectCue reprojects
        // the moving world targets from the current centre eye every frame.
        IStereoLayers* CueLayers=Device->GetStereoLayers();
        if(!CueLayers) return false;
        CueDepth=1.8*GetWorld()->GetWorldSettings()->WorldToMeters;
        const double Span=CueDepth*JXWallCueLayout::CuePlaneSpan;
        IStereoLayers::FLayerDesc Desc;
        Desc.PositionType=IStereoLayers::FaceLocked;
        Desc.Transform.SetLocation(FVector(CueDepth,0.,0.));
        Desc.QuadSize=FVector2D(Span*Width/Height,Span);
        Desc.Priority=31;
        Desc.Flags=IStereoLayers::LAYER_FLAG_TEX_CONTINUOUS_UPDATE;
        Desc.TextureObj=CueTarget.Get();
        CueLayerId=CueLayers->CreateLayer(Desc);
        if(!CueLayerId)return false;
    }
    if(bEntering)
        UE_LOG(LogTemp,Display,TEXT("JX_SPATIAL_HUD stereo=%d follow=%d compositor=%d depth=%.1f target=%dx%d combatSquare=%d"),
            int32(bStereo),int32(!bChart),int32(CueLayerId!=0),CueDepth,Width,Height,bChart?0:Height);
    UCanvas* Target=nullptr;
    FVector2D Size;
    FDrawToRenderTargetContext Context;
    UKismetRenderingLibrary::BeginDrawCanvasToRenderTarget(this,CueTarget,Target,Size,Context);
    if (!Target) return false;
    // A matching transparent clear binding uses the render-pass clear on
    // Vulkan instead of a full target quad and an extra transition to SRV.
    Target->Canvas->Clear(FLinearColor::Transparent);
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
    if(CueLayerId)
        if(const auto Device=CueDevice.Pin())
            if(IStereoLayers* CueLayers=Device->GetStereoLayers()) CueLayers->DestroyLayer(CueLayerId);
    CueLayerId=0;
    if(IsValid(CueSurface) && CueSurface->IsVisible()) CueSurface->SetVisibility(false);
    CueDepth=0.;
    LastCueFrame=MAX_uint64;
    if (bRelease)
    {
        CueDevice.Reset();
        if(IsValid(CueSurface)) CueSurface->DestroyComponent();
        CueSurface=nullptr;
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
