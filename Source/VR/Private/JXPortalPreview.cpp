#include "JXPortalPreview.h"
#include "JXAuxiliaryPreview.h"
#include "JXOpenXR.h"
#include "JXPortalCompositeExperiment.h"
#include "JXPortal.h"
#include "JXRhythmStage.h"
#include "JXWallConcert.h"
#include "JXRealityWorldManager.h"
#include "Camera/PlayerCameraManager.h"
#include "Camera/CameraComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "UnrealClient.h"

UJXPortalPreviewComponent::UJXPortalPreviewComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UJXPortalPreviewComponent::BeginPlay()
{
    Super::BeginPlay();
    if (AJXRhythmStage::IsRhythmWorld(GetWorld()) || GetWorld()->GetAuthGameMode<AJXWallMode>())
    {
        SetComponentTickEnabled(false);
        return;
    }
#if PLATFORM_ANDROID
    if (bPreviewEnabled && ApplyFocus3Panorama())
    {
        SetComponentTickEnabled(true);
        return;
    }
    const bool bUseBakedAperture = true;
#else
    const bool bUseBakedAperture = JXOpenXR::IsHeadsetAvailable() ||
        FParse::Param(FCommandLine::Get(), TEXT("JXUseBakedPortalPreviews"));
#endif
    if (bUseBakedAperture)
    {
        if (bPreviewEnabled && !ApplyBakedPreview())
        {
            if (AJXPortal* Portal = Cast<AJXPortal>(GetOwner()))
            {
                Portal->DoorVisual->SetVisibility(false);
                Portal->Label->SetVisibility(true);
            }
        }
        SetComponentTickEnabled(false);
        return;
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("JXFlatPortals")))
    {
        SetComponentTickEnabled(false);
        return;
    }
    if (!bPreviewEnabled || !PreviewMaterial || !CreatePreview()) SetComponentTickEnabled(false);
}

bool UJXPortalPreviewComponent::ApplyFocus3Panorama()
{
    AJXPortal* Portal = Cast<AJXPortal>(GetOwner());
    if (!Portal || !Portal->DoorVisual) return false;
    const FString MapName = Portal->DestinationMap.GetAssetName();
    constexpr const TCHAR* Prefix = TEXT("L_JX_Outdoor");
    if (!MapName.StartsWith(Prefix)) return false;
    const FString Theme = MapName.RightChop(FCString::Strlen(Prefix));
    if (Theme != TEXT("City") && Theme != TEXT("Grove") && Theme != TEXT("Astral")) return false;

    const FString TextureName = TEXT("T_JX_Panorama_") + Theme;
    const FString TexturePath = FString::Printf(TEXT("/Game/BetweenWorlds/PortalPreviews/%s.%s"), *TextureName, *TextureName);
    UTexture2D* Atlas = LoadObject<UTexture2D>(nullptr, *TexturePath);
    UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/BetweenWorlds/PortalPreviews/M_JX_XRPortalPanorama.M_JX_XRPortalPanorama"));
    if (!Atlas || !Material) return false;
    DynamicMaterial = UMaterialInstanceDynamic::Create(Material, this);
    if (!DynamicMaterial) return false;
    DynamicMaterial->SetTextureParameterValue(TEXT("PortalAtlas"), Atlas);
    DynamicMaterial->SetVectorParameterValue(TEXT("PortalRim"), Portal->PortalColor * 2.5f);
    Portal->DoorVisual->SetMaterial(0, DynamicMaterial);
    Portal->DoorVisual->SetVisibility(true);
    UpdatePanoramaTransform();
    bUsingPanorama = true;
    UE_LOG(LogTemp, Display, TEXT("JX portal '%s': head-dependent panorama ready (%s)"), *GetNameSafe(Portal), *Theme);
    return true;
}

void UJXPortalPreviewComponent::UpdatePanoramaTransform()
{
    const FTransform& Transform = GetOwner()->GetActorTransform();
    if (bUsingPanorama && Transform.Equals(LastPanoramaTransform)) return;
    LastPanoramaTransform = Transform;
    const FVector Forward = (-Transform.GetUnitAxis(EAxis::X)).GetSafeNormal2D();
    const FVector Right = FVector::CrossProduct(FVector::UpVector, Forward);
    const FVector Origin = Transform.GetLocation() + FVector(0., 0., 25.);
    DynamicMaterial->SetVectorParameterValue(TEXT("PanoramaOrigin"), FLinearColor(Origin.X, Origin.Y, Origin.Z));
    DynamicMaterial->SetVectorParameterValue(TEXT("PanoramaForward"), FLinearColor(Forward.X, Forward.Y, Forward.Z));
    DynamicMaterial->SetVectorParameterValue(TEXT("PanoramaRight"), FLinearColor(Right.X, Right.Y, Right.Z));
}

bool UJXPortalPreviewComponent::ApplyBakedPreview()
{
    AJXPortal* Portal = Cast<AJXPortal>(GetOwner());
    if (!Portal || !Portal->DoorVisual || Portal->DestinationMap.IsNull()) return false;
    const FString MapName = Portal->DestinationMap.GetAssetName();
    const TCHAR* Prefix = TEXT("L_JX_Outdoor");
    if (!MapName.StartsWith(Prefix)) return false;
    FString Theme = MapName.RightChop(FCString::Strlen(Prefix));
#if PLATFORM_ANDROID
    const bool bLiveReturn = Theme == TEXT("Reality");
#else
    const bool bLiveReturn = false;
#endif
    if (Theme == TEXT("Reality") && !bLiveReturn)
    {
        switch (Portal->OverlayTheme)
        {
            case EJXPrototypeArea::City: Theme += TEXT("City"); break;
            case EJXPrototypeArea::Grove: Theme += TEXT("Grove"); break;
            case EJXPrototypeArea::Astral: Theme += TEXT("Astral"); break;
            default: return false;
        }
    }
    constexpr const TCHAR* PreviewRoot = TEXT("/Game/BetweenWorlds/PortalPreviews");
    const FString TextureName = TEXT("T_JX_Portal_") + Theme;
    const FString TexturePath = FString::Printf(TEXT("%s/%s.%s"), PreviewRoot, *TextureName, *TextureName);
    UTexture2D* Texture = bLiveReturn ? nullptr : LoadObject<UTexture2D>(nullptr, *TexturePath);
    UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/BetweenWorlds/PortalPreviews/M_JX_XRPortalAperture.M_JX_XRPortalAperture"));
    if (!Material || (!bLiveReturn && !Texture))
    {
        UE_LOG(LogTemp, Warning, TEXT("JX portal '%s': missing cooked XR portal preview for '%s'"),
            *GetNameSafe(Portal), *MapName);
        return false;
    }
    DynamicMaterial = UMaterialInstanceDynamic::Create(Material, this);
    if (!DynamicMaterial) return false;
    if (Texture) DynamicMaterial->SetTextureParameterValue(TEXT("PortalView"), Texture);
    const FLinearColor Rim = Portal->PortalColor * 2.5f;
    DynamicMaterial->SetVectorParameterValue(TEXT("PortalRim"), Rim);
    DynamicMaterial->SetScalarParameterValue(TEXT("FillAperture"), bLiveReturn || bXRApertureTransparent ? 0.f : 1.f);
    bUsingBakedPreview = true;
    Portal->DoorVisual->SetMaterial(0, DynamicMaterial);
    Portal->DoorVisual->SetVisibility(true);
    if (bLiveReturn)
    {
        UE_LOG(LogTemp, Display, TEXT("JX portal '%s': live XR return aperture rim ready"), *GetNameSafe(Portal));
    }
    else
    {
        UE_LOG(LogTemp, Display, TEXT("JX portal '%s': baked XR scene aperture ready (%s)"), *GetNameSafe(Portal), *TextureName);
    }
    return true;
}

void UJXPortalPreviewComponent::SetXRApertureTransparent(bool bTransparent)
{
    if (bXRApertureTransparent == bTransparent) return;
    bXRApertureTransparent = bTransparent;
    if (bUsingBakedPreview && DynamicMaterial)
        DynamicMaterial->SetScalarParameterValue(TEXT("FillAperture"), bTransparent ? 0.f : 1.f);
}

bool UJXPortalPreviewComponent::CreatePreview()
{
    AJXPortal* Portal = Cast<AJXPortal>(GetOwner());
    if (!Portal || !Portal->DoorVisual || !GetWorld()) return false;
    RenderTarget = PreviewTargetTemplate
        ? DuplicateObject<UTextureRenderTarget2D>(PreviewTargetTemplate, this)
        : NewObject<UTextureRenderTarget2D>(this, NAME_None, RF_Transient);
    if (!RenderTarget) return false;
    // Independent destination captures need more low-light precision before
    // display encoding. Keep legacy proxy portals at their previous footprint.
    RenderTarget->RenderTargetFormat = bUseAuxiliaryDestination ? RTF_RGBA16f : RTF_RGBA8;
    // SceneCapture tonemapping must use the same output gamma as the active
    // desktop viewport; a float render target otherwise defaults to gamma 1.
    if (bUseAuxiliaryDestination && GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport)
        RenderTarget->TargetGamma = GEngine->GameViewport->Viewport->GetDisplayGamma();
    RenderTarget->bAutoGenerateMips = false;
    RenderTarget->InitAutoFormat(FMath::Clamp(PreviewWidth, 128, 2048), FMath::Clamp(PreviewWidth * 9 / 16, 72, 2048));
    TargetWidth = RenderTarget->SizeX;
    TargetHeight = RenderTarget->SizeY;
    RenderTarget->UpdateResourceImmediate(true);

    Capture = NewObject<USceneCaptureComponent2D>(Portal, NAME_None, RF_Transient);
    if (!Capture) return false;
    Portal->AddInstanceComponent(Capture);
    Capture->SetupAttachment(Portal->GetRootComponent());
    Capture->bCaptureEveryFrame = false;
    Capture->bCaptureOnMovement = false;
    Capture->bAlwaysPersistRenderingState = bPersistCaptureHistory;
    Capture->bUseRayTracingIfEnabled = false;
    Capture->CaptureSource = SCS_FinalColorLDR;
    Capture->TextureTarget = RenderTarget;
    Capture->PostProcessBlendWeight = 1.f;
    Capture->PostProcessSettings.bOverride_AutoExposureMethod = true;
    Capture->PostProcessSettings.AutoExposureMethod = AEM_Manual;
    Capture->PostProcessSettings.bOverride_AutoExposureBias = true;
    Capture->PostProcessSettings.AutoExposureBias = CaptureExposureBias;
    Capture->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
    Capture->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure = false;
    Capture->PostProcessSettings.bOverride_ColorGain = true;
    Capture->PostProcessSettings.ColorGain = FVector4(PreviewTint.R, PreviewTint.G, PreviewTint.B, 1.f);
    // A destination preview must not inherit the current world's full-screen tint.
    if (!ShowOnlyActorTag.IsNone())
    {
        Capture->PostProcessSettings.bOverride_SceneColorTint = true;
        Capture->PostProcessSettings.SceneColorTint = FLinearColor::White;
    }
    Capture->RegisterComponent();

    if (!ShowOnlyActorTag.IsNone())
    {
        Capture->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
        int32 Count = 0;
        for (TActorIterator<AActor> It(GetWorld()); It; ++It)
        {
            if (It->ActorHasTag(ShowOnlyActorTag)) { Capture->ShowOnlyActorComponents(*It, true); ++Count; }
        }
        if (!Count) UE_LOG(LogTemp, Warning, TEXT("JX preview '%s' has no proxy actors tagged '%s'"), *GetNameSafe(Portal), *ShowOnlyActorTag.ToString());
    }

    // Hide the entire frame, label and surface in the capture to avoid showing
    // the doorway recursively inside its own preview.
    for (TActorIterator<AJXPortal> It(GetWorld()); It; ++It)
        Capture->HideActorComponents(*It, true);
    if (APawn* Player = UGameplayStatics::GetPlayerPawn(this, 0)) Capture->HideActorComponents(Player, true);

    DynamicMaterial = UMaterialInstanceDynamic::Create(PreviewMaterial, this);
    if (!DynamicMaterial) return false;
    DynamicMaterial->SetTextureParameterValue(TEXT("PortalView"), RenderTarget);
    DynamicMaterial->SetScalarParameterValue(TEXT("PreviewExposureGain"), FMath::Max(0.f, PreviewExposureGain));
    DynamicMaterial->SetVectorParameterValue(TEXT("PreviewMaterialTint"), PreviewMaterialTint);
    Portal->DoorVisual->SetMaterial(0, DynamicMaterial);
    Portal->DoorVisual->SetVisibility(true);

    if (bUseAuxiliaryDestination && !Portal->DestinationMap.IsNull())
    {
        // The owner component shares the transient RT with the proxy capture.
        // Its world is cached by the GameInstance; it is not destroyed when
        // a portal or main level is unloaded during normal map traversal.
        AuxiliaryPreview = NewObject<UJXAuxiliaryPreviewComponent>(Portal, NAME_None, RF_Transient);
        if (AuxiliaryPreview)
        {
            Portal->AddInstanceComponent(AuxiliaryPreview);
            AuxiliaryPreview->RegisterComponent();
            AddTickPrerequisiteComponent(AuxiliaryPreview);
            if (!AuxiliaryPreview->BeginLoad(Portal->DestinationMap, RenderTarget))
            {
                UE_LOG(LogTemp, Warning, TEXT("JX preview '%s': destination capture unavailable; using proxy"), *GetNameSafe(Portal));
                bReportedAuxiliaryFailure = true;
            }
        }
    }
    return true;
}

void UJXPortalPreviewComponent::UpdateSize(int32 ViewWidth, int32 ViewHeight)
{
    if (!RenderTarget || ViewWidth <= 0 || ViewHeight <= 0) return;
    const int32 DesiredWidth = bMatchViewportResolution
        ? FMath::Clamp(ViewWidth, 128, FMath::Clamp(MaximumPreviewWidth, 128, 4096))
        : FMath::Clamp(PreviewWidth, 128, 2048);
    const int32 DesiredHeight = FMath::Clamp(FMath::RoundToInt(static_cast<float>(DesiredWidth) * ViewHeight / ViewWidth), 72, 4096);
    if (TargetWidth == DesiredWidth && TargetHeight == DesiredHeight) return;
    TargetWidth = DesiredWidth;
    TargetHeight = DesiredHeight;
    RenderTarget->ResizeTarget(TargetWidth, TargetHeight);
}

bool UJXPortalPreviewComponent::IsConservativelyVisible(const APlayerCameraManager* Camera, int32 ViewWidth, int32 ViewHeight) const
{
    const AJXPortal* Portal = Cast<AJXPortal>(GetOwner());
    if (!Camera || !Portal || !Portal->DoorVisual || ViewWidth <= 0 || ViewHeight <= 0) return true;
    const FVector Offset = Portal->DoorVisual->Bounds.Origin - Camera->GetCameraLocation();
    const float Distance = Offset.Size();
    const float Radius = Portal->DoorVisual->Bounds.SphereRadius;
    if (Distance <= Radius || Distance <= KINDA_SMALL_NUMBER) return true;
    // The diagonal FOV encloses the entire rectangular viewport, unlike a simple
    // horizontal-FOV cone which incorrectly excludes objects in screen corners.
    const float Aspect = static_cast<float>(ViewWidth) / ViewHeight;
    const float HalfHorizontal = FMath::DegreesToRadians(FMath::Clamp(Camera->GetFOVAngle(), 1.f, 175.f) * .5f);
    const float HorizontalTan = FMath::Tan(HalfHorizontal);
    const float VerticalTan = HorizontalTan / FMath::Max(Aspect, .01f);
    const float Diagonal = FMath::Atan(FMath::Sqrt(FMath::Square(HorizontalTan) + FMath::Square(VerticalTan)));
    const float AngularRadius = FMath::Asin(FMath::Clamp(Radius / Distance, 0.f, 1.f));
    const float Limit = FMath::Min(PI, Diagonal + AngularRadius + FMath::DegreesToRadians(FMath::Clamp(VisibilityMarginDegrees, 0.f, 30.f)));
    return FVector::DotProduct(Camera->GetCameraRotation().Vector(), Offset / Distance) >= FMath::Cos(Limit);
}

void UJXPortalPreviewComponent::TryBindComposite(APlayerController* Controller)
{
    if (!bUsePostTonemapComposite || bCompositeAttempted || SharedComposite.IsValid() || !IsValid(Controller)) return;
    // Actors can BeginPlay before the player is possessed. Wait for an active
    // camera rather than permanently disabling the compositor on that frame.
    APawn* Pawn = Controller->GetPawn();
    UCameraComponent* PlayerCamera = IsValid(Pawn) ? Pawn->FindComponentByClass<UCameraComponent>() : nullptr;
    if (!IsValid(PlayerCamera) || !PlayerCamera->IsActive()) return;
    bCompositeAttempted = true;
    AJXPortal* Portal = Cast<AJXPortal>(GetOwner());
    int32 Slot = INDEX_NONE;
    if (Portal)
    {
        switch (Portal->OverlayTheme)
        {
            case EJXPrototypeArea::City: Slot = 0; break;
            case EJXPrototypeArea::Grove: Slot = 1; break;
            case EJXPrototypeArea::Astral: Slot = 2; break;
            default: break;
        }
    }
    const IConsoleVariable* CustomDepth = IConsoleManager::Get().FindConsoleVariable(TEXT("r.CustomDepth"));
    if (!Portal || !IsValid(Portal->DoorVisual) || !IsValid(RenderTarget) || !IsValid(PostProcessMaterial) ||
        Slot == INDEX_NONE || !CustomDepth || CustomDepth->GetInt() != 3)
    {
        UE_LOG(LogTemp, Warning, TEXT("JX composite '%s': missing material, valid theme, camera or r.CustomDepth=3; keeping portal surface"), *GetNameSafe(GetOwner()));
        return;
    }

    // One controller owns one compositor and one camera blendable shared by all
    // three portals. Do not call StartComposite again for an active instance.
    UJXPortalCompositeExperiment* Composite = Controller->FindComponentByClass<UJXPortalCompositeExperiment>();
    bool bCreated = false;
    if (!IsValid(Composite))
    {
        Composite = NewObject<UJXPortalCompositeExperiment>(Controller, NAME_None, RF_Transient);
        if (Composite)
        {
            Controller->AddInstanceComponent(Composite);
            Composite->RegisterComponent();
            bCreated = true;
            if (!Composite->StartComposite(PlayerCamera, PostProcessMaterial))
            {
                Composite->DestroyComponent();
                Composite = nullptr;
            }
        }
    }
    if (!IsValid(Composite) || !Composite->IsActiveFor(PlayerCamera, PostProcessMaterial) ||
        !Composite->BindPortal(Slot, Portal->DoorVisual, RenderTarget, 181 + Slot))
    {
        if (bCreated && IsValid(Composite) && !Composite->HasBoundPortals())
        {
            Composite->StopComposite();
            Composite->DestroyComponent();
        }
        UE_LOG(LogTemp, Warning, TEXT("JX composite '%s': shared camera/material or theme slot unavailable; keeping portal surface"), *GetNameSafe(Portal));
        return;
    }
    SharedComposite = Composite;
    CompositeSlot = Slot;
    UE_LOG(LogTemp, Display, TEXT("JX composite '%s': bound shared slot %d stencil %d"), *GetNameSafe(Portal), Slot, 181 + Slot);
}

void UJXPortalPreviewComponent::ReleaseComposite()
{
    UJXPortalCompositeExperiment* Composite = SharedComposite.Get();
    AJXPortal* Portal = Cast<AJXPortal>(GetOwner());
    if (IsValid(Composite) && Portal && Portal->DoorVisual && CompositeSlot != INDEX_NONE)
    {
        Composite->UnbindPortal(CompositeSlot, Portal->DoorVisual);
        // Destroy only after our own slot is released and no other gate is bound.
        if (!Composite->HasBoundPortals())
        {
            Composite->StopComposite();
            Composite->DestroyComponent();
        }
    }
    SharedComposite.Reset();
    CompositeSlot = INDEX_NONE;
    bCompositeAttempted = false;
}

void UJXPortalPreviewComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    if (bUsingPanorama)
    {
        UpdatePanoramaTransform();
        return;
    }
    if (!bPreviewEnabled || !Capture || !RenderTarget) return;
    TimeUntilCapture -= DeltaTime;
    APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0);
    if (!PC || !PC->PlayerCameraManager) return;
    if (bUsePostTonemapComposite)
    {
        if (!SharedComposite.IsValid() && CompositeSlot != INDEX_NONE)
        {
            CompositeSlot = INDEX_NONE;
            bCompositeAttempted = false;
        }
        TryBindComposite(PC);
    }
    else
    {
        if (SharedComposite.IsValid()) ReleaseComposite();
        // Explicitly toggling the feature back on permits a fresh attempt after
        // the camera, material, or custom-depth settings have been repaired.
        bCompositeAttempted = false;
    }
    int32 Width = 0, Height = 0;
    PC->GetViewportSize(Width, Height);
    APlayerCameraManager* Camera = PC->PlayerCameraManager;
    if (bSkipCaptureWhenOffscreen && !IsConservativelyVisible(Camera, Width, Height))
    {
        ++OffscreenTicks;
        return;
    }
    ++EligibleTicks;
    if (!bCaptureEveryFrameWhileVisible && TimeUntilCapture > 0.f) return;
    TimeUntilCapture = FMath::Max(UpdateIntervalSeconds, 0.016f);
    UpdateSize(Width, Height);
    USceneCaptureComponent2D* ActiveCapture = Capture;
    const bool bAuxReady = bUseAuxiliaryDestination && IsValid(AuxiliaryPreview) && AuxiliaryPreview->IsReady();
    if (bAuxReady && IsValid(AuxiliaryPreview->GetCapture()))
    {
        ActiveCapture = AuxiliaryPreview->GetCapture();
        if (!bUsingAuxiliaryCapture)
        {
            bUsingAuxiliaryCapture = true;
            UE_LOG(LogTemp, Display, TEXT("JX preview '%s': using independent destination capture"), *GetNameSafe(GetOwner()));
        }
    }
    else
    {
        bUsingAuxiliaryCapture = false;
        if (bUseAuxiliaryDestination && IsValid(AuxiliaryPreview) && AuxiliaryPreview->HasFailed() && !bReportedAuxiliaryFailure)
        {
            bReportedAuxiliaryFailure = true;
            UE_LOG(LogTemp, Warning, TEXT("JX preview '%s': destination capture failed; using proxy"), *GetNameSafe(GetOwner()));
        }
    }
    ActiveCapture->bAlwaysPersistRenderingState = bPersistCaptureHistory;
    ActiveCapture->SetWorldLocationAndRotation(Camera->GetCameraLocation(), Camera->GetCameraRotation());
    ActiveCapture->FOVAngle = Camera->GetFOVAngle();

    if (!bAuxReady)
    {
        // Legacy proxy compatibility. The real destination capture deliberately
        // does not inherit this source-world gain/exposure override.
        FLinearColor Gain = PreviewTint;
        const AJXPortal* Portal = Cast<AJXPortal>(GetOwner());
        if (Portal)
            for (TActorIterator<AJXRealityWorldManager> It(GetWorld()); It; ++It)
                if (It->CurrentTheme == Portal->OverlayTheme) { Gain = FLinearColor::White; break; }
        Capture->PostProcessSettings.ColorGain = FVector4(Gain.R, Gain.G, Gain.B, 1.f);
        Capture->PostProcessSettings.AutoExposureBias = CaptureExposureBias;
    }
    if (DynamicMaterial)
    {
        DynamicMaterial->SetScalarParameterValue(TEXT("PreviewExposureGain"), bAuxReady ? 1.f : FMath::Max(0.f, PreviewExposureGain));
        DynamicMaterial->SetVectorParameterValue(TEXT("PreviewMaterialTint"), bAuxReady ? FLinearColor::White : PreviewMaterialTint);
    }
    ActiveCapture->CaptureScene();
    ++CaptureRequests;
    const double Now = GetWorld()->GetTimeSeconds();
    LastCaptureIntervalSeconds = LastCaptureTimeSeconds < 0.0 ? 0.f : static_cast<float>(Now - LastCaptureTimeSeconds);
    LastCaptureTimeSeconds = Now;
}

void UJXPortalPreviewComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    ReleaseComposite();
    if (IsValid(AuxiliaryPreview))
    {
        RemoveTickPrerequisiteComponent(AuxiliaryPreview);
        AuxiliaryPreview->DestroyComponent();
    }
    AuxiliaryPreview = nullptr;
    if (Capture) Capture->DestroyComponent();
    Capture = nullptr;
    RenderTarget = nullptr;
    DynamicMaterial = nullptr;
    bUsingBakedPreview = false;
    Super::EndPlay(EndPlayReason);
}
