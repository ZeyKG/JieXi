#include "JXRhythmPortalViews.h"

#include "BWBallEmitter.h"
#include "JXAuxiliaryPreview.h"
#include "JXCityHandPhase.h"
#include "JXHealthBarComponent.h"
#include "JXPortal.h"
#include "Components/AudioComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/LightComponentBase.h"
#include "Components/MeshComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/LocalPlayer.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "SceneView.h"
#include "UObject/ConstructorHelpers.h"
#include "UObject/UnrealType.h"

namespace
{
constexpr float DesktopCaptureInterval = 1.f / 30.f;
constexpr float MobileCaptureInterval = 1.f / 18.f;
constexpr double MobileCaptureFacing = .20;
constexpr double BossStationDistanceCm = 150.;
// The current central arena and all six default threshold samples hit Cube34 at this height.
constexpr double GroveArenaFloorZCm = -89.554;
constexpr double MinimumProjectionDistanceCm = 1.;
constexpr double DesktopViewportCropDepthCm = 100.;
const FName CityMap(TEXT("L_JX_OutdoorCity"));
const FName GroveMap(TEXT("L_JX_OutdoorGrove"));
const FName AstralMap(TEXT("L_JX_OutdoorAstral"));
const FName PortalViewParameter(TEXT("PortalView"));
const FName PortalRimParameter(TEXT("PortalRim"));
const FName FillApertureParameter(TEXT("FillAperture"));
const FName PreviewExposureGainParameter(TEXT("PreviewExposureGain"));
const FName PortalUVScaleBiasParameter(TEXT("PortalUVScaleBias"));

struct FPortalClipVertex
{
    FVector2D UV;
    FVector4 Clip;
};

FBox2D VisibleApertureUVs(const FMatrix& ViewProjection, const FVector& Center,
    const FVector& Horizontal, const FVector& Down)
{
    const FBox2D Full(FVector2D::ZeroVector, FVector2D(1., 1.));
    TArray<FPortalClipVertex, TInlineAllocator<12>> Polygon;
    for (const FVector2D UV : {Full.Min, FVector2D(1., 0.), Full.Max, FVector2D(0., 1.)})
    {
        const FVector Point = Center + Horizontal * (UV.X - .5) + Down * (UV.Y - .5);
        Polygon.Add({UV, ViewProjection.TransformFVector4(FVector4(Point, 1.))});
    }

    // Clip in homogeneous coordinates so the UVs remain linear on the physical doorway plane.
    const FVector4 ViewPlanes[] = {FVector4(1., 0., 0., 1.), FVector4(-1., 0., 0., 1.), FVector4(0., 1., 0., 1.),
        FVector4(0., -1., 0., 1.), FVector4(0., 0., -1., 1.)};
    TArray<FPortalClipVertex, TInlineAllocator<12>> Clipped;
    for (const FVector4& Plane : ViewPlanes)
    {
        if (Polygon.IsEmpty()) return Full;
        Clipped.Reset();
        FPortalClipVertex Previous = Polygon.Last();
        double PreviousSide = Dot4(Previous.Clip, Plane);
        for (const FPortalClipVertex& Vertex : Polygon)
        {
            const double Side = Dot4(Vertex.Clip, Plane);
            if ((PreviousSide >= 0.) != (Side >= 0.))
            {
                const double T = PreviousSide / (PreviousSide - Side);
                Clipped.Add({FMath::Lerp(Previous.UV, Vertex.UV, T), FMath::Lerp(Previous.Clip, Vertex.Clip, T)});
            }
            if (Side >= 0.) Clipped.Add(Vertex);
            Previous = Vertex;
            PreviousSide = Side;
        }
        Swap(Polygon, Clipped);
    }

    if (Polygon.IsEmpty()) return Full;
    FBox2D Bounds(ForceInit);
    for (const FPortalClipVertex& Vertex : Polygon) Bounds += Vertex.UV;
    const FVector2D Size = Bounds.GetSize();
    if (Size.GetMin() < .004) return Full;
    const FVector2D Margin = Size * .05;
    return FBox2D((Bounds.Min - Margin).ComponentMax(Full.Min), (Bounds.Max + Margin).ComponentMin(Full.Max));
}

bool IsGatePart(const AActor& Actor)
{
    for (const AActor* Parent = &Actor; Parent; Parent = Parent->GetAttachParentActor())
        if (Parent->IsA<AJXPortal>() || Parent->ActorHasTag(TEXT("JX_PortalReferenceFrame"))) return true;
    return false;
}

double FindAuthoredFloor(ULevel& Level, FName Map)
{
    const double ExpectedFloor = Map == GroveMap ? GroveArenaFloorZCm : 0.0;
    double Floor = ExpectedFloor;
    double Closest = 160.;
    const UStaticMeshComponent* Ground = nullptr;
    for (const AActor* Actor : Level.Actors)
    {
        if (!IsValid(Actor) || Actor->IsHidden() || IsGatePart(*Actor)) continue;
        for (const UStaticMeshComponent* Mesh : TInlineComponentArray<UStaticMeshComponent*>(Actor))
        {
            if (!IsValid(Mesh) || !Mesh->GetStaticMesh() || !Mesh->IsVisible() ||
                Mesh->GetCollisionEnabled() == ECollisionEnabled::NoCollision) continue;
            const FBox Bounds = Mesh->GetStaticMesh()->GetBoundingBox().TransformBy(Mesh->GetComponentTransform());
            const FVector Extent = Bounds.GetExtent();
            if (Extent.X < 220. || Extent.Y < 220. || Extent.Z > 150. ||
                Bounds.Min.X > -35. || Bounds.Min.Y > -35. || Bounds.Max.X < 35. || Bounds.Max.Y < 35.) continue;
            const double Distance = FMath::Abs(Bounds.Max.Z - ExpectedFloor);
            if (Distance >= Closest) continue;
            Floor = Bounds.Max.Z;
            Closest = Distance;
            Ground = Mesh;
        }
    }
    UE_LOG(LogTemp, Display, TEXT("JX_RHYTHM_ALIGNED floor map=%s authored-z=%.2f component=%s"),
        *Map.ToString(), Floor, Ground ? *Ground->GetPathName() : TEXT("authored-default"));
    return Floor;
}
}

UJXRhythmPortalViews::UJXRhythmPortalViews()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bStartWithTickEnabled = false;
    PrimaryComponentTick.TickGroup = TG_PostUpdateWork;

    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Aperture(
        TEXT("/Game/BetweenWorlds/PortalPreviews/M_JX_XRPortalAperture.M_JX_XRPortalAperture"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> AlignedAperture(
        TEXT("/Game/BetweenWorlds/PortalPreviews/M_JX_RhythmAlignedAperture.M_JX_RhythmAlignedAperture"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> GroveShell(
        TEXT("/Game/BetweenWorlds/Art/SM_JX_GroveConduit.SM_JX_GroveConduit"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> AstralShell(
        TEXT("/Game/BetweenWorlds/Art/SM_JX_AstralArmillary.SM_JX_AstralArmillary"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> CityAccent(
        TEXT("/Game/BetweenWorlds/Materials/M_JX_CityAccent.M_JX_CityAccent"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> GroveAccent(
        TEXT("/Game/BetweenWorlds/Materials/M_JX_GroveAccent.M_JX_GroveAccent"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> AstralAccent(
        TEXT("/Game/BetweenWorlds/Materials/M_JX_AstralAccent.M_JX_AstralAccent"));
    ApertureMaterial = Aperture.Object;
    AlignedApertureMaterial = AlignedAperture.Object;
    CoreMesh = Sphere.Object;
    GroveShellMesh = GroveShell.Object;
    AstralShellMesh = AstralShell.Object;
    CoreMaterials.Add(CityMap, CityAccent.Object);
    CoreMaterials.Add(GroveMap, GroveAccent.Object);
    CoreMaterials.Add(AstralMap, AstralAccent.Object);
}

bool UJXRhythmPortalViews::Load(const TSoftObjectPtr<UWorld>& Destination, FName BossActorName, int32 ViewCount, float SideDegrees)
{
    check(ViewCount == 1 || ViewCount == 3);
    SideDegrees = FMath::Clamp(SideDegrees, 32.f, 50.f);
    if (!bAligned && !bFailed && Destination == LoadedDestination && BossActorName == LoadedBossName && Views.Num() == ViewCount
        && FMath::IsNearlyEqual(SideViewDegrees, SideDegrees))
    {
        return true;
    }

    Clear();
    if (!GetOwner() || !IsRegistered() || Destination.IsNull() || !ApertureMaterial)
    {
        bFailed = true;
        return false;
    }

    LoadedDestination = Destination;
    LoadedBossName = BossActorName;
    SideViewDegrees = SideDegrees;
    bMobileCaptureBudget = PLATFORM_ANDROID || FParse::Param(FCommandLine::Get(), TEXT("JXRhythmMobilePreview"));
    Views.SetNum(ViewCount);
    for (FJXRhythmPortalView& View : Views)
    {
        View.Target = NewObject<UTextureRenderTarget2D>(this, NAME_None, RF_Transient);
        View.Target->RenderTargetFormat = RTF_RGBA8_SRGB;
        View.Target->ClearColor = FLinearColor::Black;
        View.Target->InitAutoFormat(bMobileCaptureBudget ? 192 : 360, bMobileCaptureBudget ? 256 : 480);
        View.Material = UMaterialInstanceDynamic::Create(ApertureMaterial, this);
        View.Material->SetTextureParameterValue(PortalViewParameter, View.Target);
        View.Material->SetScalarParameterValue(FillApertureParameter, 1.f);
        View.Preview = NewObject<UJXAuxiliaryPreviewComponent>(GetOwner(), NAME_None, RF_Transient);
        View.Preview->RegisterComponent();
        if (!View.Preview->BeginLoad(Destination, View.Target))
        {
            UE_LOG(LogTemp, Warning, TEXT("JX_RHYTHM_VIEWS failed to request %s"), *Destination.GetAssetName());
            Clear();
            bFailed = true;
            return false;
        }
    }

    SetComponentTickEnabled(true);
    return true;
}

bool UJXRhythmPortalViews::LoadAligned(const TSoftObjectPtr<UWorld>& Destination, FName BossActorName,
    ULevel* InRealityLevel, const FTransform& StageFloorFrame, int32 ViewCount)
{
    Clear();
    if (ViewCount != 3 || !GetOwner() || !IsRegistered() || !ApertureMaterial || Destination.IsNull() ||
        !IsValid(InRealityLevel) || InRealityLevel->GetWorld() != GetWorld() || StageFloorFrame.ContainsNaN())
    {
        bFailed = true;
        return false;
    }
    bAligned = true;
    RealityLevel = InRealityLevel;
    AlignedFrame = FTransform(FRotator(0., StageFloorFrame.Rotator().Yaw, 0.), StageFloorFrame.GetLocation());
    ViewerEye = AlignedFrame.GetLocation() + FVector(0., 0., 160.);
    ViewerForward = AlignedFrame.GetUnitAxis(EAxis::X);
    LoadedDestination = Destination;
    LoadedBossName = BossActorName;
    bMobileCaptureBudget = PLATFORM_ANDROID || FParse::Param(FCommandLine::Get(), TEXT("JXRhythmMobilePreview"));

    ULevelStreamingDynamic::FLoadLevelInstanceParams Params(GetWorld(),
        UWorld::RemovePIEPrefix(Destination.ToSoftObjectPath().GetLongPackageName()), FTransform::Identity);
    Params.bInitiallyVisible = false;
    Params.bLoadAsTempPackage = true;
    bool bAccepted = false;
    AlignedStream = ULevelStreamingDynamic::LoadLevelInstance(Params, bAccepted);
    if (!bAccepted || !IsValid(AlignedStream))
    {
        Clear();
        bFailed = true;
        return false;
    }
    Views.SetNum(ViewCount);
    for (FJXRhythmPortalView& View : Views)
    {
        View.Target = NewObject<UTextureRenderTarget2D>(this, NAME_None, RF_Transient);
        // Desktop apertures feed scene-linear light to the main view, which applies its tone mapping once.
        View.Target->RenderTargetFormat = PLATFORM_ANDROID ? RTF_RGBA8_SRGB : RTF_RGBA16f;
        View.Target->ClearColor = FLinearColor::Black;
        View.Target->InitAutoFormat(bMobileCaptureBudget ? 192 : 360, bMobileCaptureBudget ? 256 : 480);
        View.Material = UMaterialInstanceDynamic::Create(
            AlignedApertureMaterial ? AlignedApertureMaterial.Get() : ApertureMaterial.Get(), this);
        View.Material->SetTextureParameterValue(PortalViewParameter, View.Target);
        View.Material->SetScalarParameterValue(FillApertureParameter, 1.f);

        View.Material->SetScalarParameterValue(PreviewExposureGainParameter, 1.f);
        View.AlignedCapture = NewObject<USceneCaptureComponent2D>(GetOwner(), NAME_None, RF_Transient);
        View.AlignedCapture->bCaptureEveryFrame = false;
        View.AlignedCapture->bCaptureOnMovement = false;
        View.AlignedCapture->CaptureSource = PLATFORM_ANDROID ? SCS_FinalColorLDR : SCS_SceneColorHDRNoAlpha;
        View.AlignedCapture->TextureTarget = View.Target;
        View.AlignedCapture->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
        View.AlignedCapture->RegisterComponent();
    }
    UE_LOG(LogTemp, Display, TEXT("JX_RHYTHM_ALIGNED requested destination=%s anchor=%s"),
        *Destination.GetAssetName(), *AlignedFrame.GetLocation().ToCompactString());
    SetComponentTickEnabled(true);
    return true;
}

ULevel* UJXRhythmPortalViews::GetDestinationLevel() const
{
    return IsValid(AlignedStream) ? AlignedStream->GetLoadedLevel() : nullptr;
}

bool UJXRhythmPortalViews::IsReady() const
{
    if (!bReady) return false;
    if (!bAligned) return true;
    for (const FJXRhythmPortalView& View : Views)
        if (View.CaptureRequests == 0) return false;
    return true;
}

void UJXRhythmPortalViews::GatherLayer(ULevel* Level, FLayer& Layer, bool bPrepareDestination)
{
    for (AActor* Actor : Level->Actors)
    {
        if (!IsValid(Actor)) continue;
        const bool bGate = IsGatePart(*Actor);
        if (bPrepareDestination)
        {
            Actor->SetActorEnableCollision(false);
            if (bGate) Actor->SetActorHiddenInGame(true);
            if (ABWBallEmitter* Emitter = Cast<ABWBallEmitter>(Actor))
            {
                Emitter->SetEmitterEnabled(false);
                if (Emitter->HealthBar) Emitter->HealthBar->SetVisibility(false);
            }
            for (UAudioComponent* Audio : TInlineComponentArray<UAudioComponent*>(Actor))
            {
                Audio->bAutoActivate = false;
                Audio->Stop();
            }
            if (FStructProperty* Settings = FindFProperty<FStructProperty>(Actor->GetClass(), TEXT("PlaybackSettings")))
                if (FBoolProperty* AutoPlay = FindFProperty<FBoolProperty>(Settings->Struct, TEXT("bAutoPlay")))
                    AutoPlay->SetPropertyValue_InContainer(Settings->ContainerPtrToValuePtr<void>(Actor), false);
        }
        if (bGate) continue;
        TArray<USceneComponent*, TInlineAllocator<16>> Components;
        Actor->GetComponents(Components);
        for (USceneComponent* Component : Components)
        {
            if (UPrimitiveComponent* Primitive = Cast<UPrimitiveComponent>(Component))
            {
                Layer.Primitives.Add(Primitive);
                Layer.CaptureOnly.Add(Primitive->bVisibleInSceneCaptureOnly);
                if (bPrepareDestination) Primitive->SetVisibleInSceneCaptureOnly(true);
            }
            else if (Component->IsA<ULightComponentBase>() || Component->IsA<USkyAtmosphereComponent>() ||
                Component->IsA<UExponentialHeightFogComponent>() || Component->IsA<UVolumetricCloudComponent>())
            {
                Layer.Environment.Add(Component);
                Layer.EnvironmentVisibility.Add(Component->IsVisible());
                if (bPrepareDestination) Component->SetVisibility(false);
            }
        }
        if (APostProcessVolume* PostProcess = Cast<APostProcessVolume>(Actor))
        {
            Layer.PostProcess.Add(PostProcess);
            Layer.PostProcessEnabled.Add(PostProcess->bEnabled);
            if (bPrepareDestination) PostProcess->bEnabled = false;
        }
    }
}

void UJXRhythmPortalViews::SetLayerMainVisibility(const FLayer& Layer, bool bMainVisible)
{
    for (int32 Index = 0; Index < Layer.Primitives.Num(); ++Index)
        if (UPrimitiveComponent* Primitive = Layer.Primitives[Index].Get())
            Primitive->SetVisibleInSceneCaptureOnly(!bMainVisible || Layer.CaptureOnly[Index]);
    SetLayerEnvironmentVisibility(Layer, bMainVisible);
}

void UJXRhythmPortalViews::SetLayerEnvironmentVisibility(const FLayer& Layer, bool bVisible)
{
    for (int32 Index = 0; Index < Layer.Environment.Num(); ++Index)
        if (USceneComponent* Environment = Layer.Environment[Index].Get())
            Environment->SetVisibility(bVisible && Layer.EnvironmentVisibility[Index]);
    for (int32 Index = 0; Index < Layer.PostProcess.Num(); ++Index)
        if (APostProcessVolume* PostProcess = Layer.PostProcess[Index].Get())
            PostProcess->bEnabled = bVisible && Layer.PostProcessEnabled[Index];
}

void UJXRhythmPortalViews::SetCaptureLayer()
{
    const FLayer& Layer = bPlayerInDestination ? RealityLayer : DestinationLayer;
    for (FJXRhythmPortalView& View : Views)
    {
        if (!View.AlignedCapture) continue;
        View.AlignedCapture->ClearShowOnlyComponents();
        for (int32 Index = 0; Index < Layer.Primitives.Num(); ++Index)
        {
            // Authored preview proxies are withheld from the walked scene and therefore from aligned windows.
            if (Layer.CaptureOnly[Index]) continue;
            if (UPrimitiveComponent* Primitive = Layer.Primitives[Index].Get())
                View.AlignedCapture->ShowOnlyComponent(Primitive);
        }
        View.CapturedRevision = 0;
        View.SecondsUntilCapture = 0.f;
    }
    UpdateBattleFlightVisibility();
    ++SceneRevision;
}

void UJXRhythmPortalViews::SetBattleFlightPrimitive(UPrimitiveComponent* Ball, bool bInDestinationLayer)
{
    if (!bAligned) return;
    UPrimitiveComponent* Previous = BattleFlightPrimitive.Get();
    if (Previous == Ball && (!Ball || bBattleFlightInDestination == bInDestinationLayer)) return;

    if (Previous != Ball)
    {
        if (Previous)
        {
            Previous->SetVisibleInSceneCaptureOnly(bPreviousBattleFlightCaptureOnly);
            for (FJXRhythmPortalView& View : Views)
                if (View.AlignedCapture) View.AlignedCapture->RemoveShowOnlyComponent(Previous);
        }
        BattleFlightPrimitive = Ball;
        bPreviousBattleFlightCaptureOnly = Ball && Ball->bVisibleInSceneCaptureOnly;
    }
    bBattleFlightInDestination = bInDestinationLayer;
    UpdateBattleFlightVisibility();
    ++SceneRevision;
}

void UJXRhythmPortalViews::UpdateBattleFlightVisibility()
{
    UPrimitiveComponent* Ball = BattleFlightPrimitive.Get();
    if (!Ball) return;
    const bool bCaptureBall = bBattleFlightInDestination != bPlayerInDestination;
    Ball->SetVisibleInSceneCaptureOnly(bCaptureBall || bPreviousBattleFlightCaptureOnly);
    for (FJXRhythmPortalView& View : Views)
    {
        if (!View.AlignedCapture) continue;
        if (bCaptureBall) View.AlignedCapture->ShowOnlyComponent(Ball);
        else View.AlignedCapture->RemoveShowOnlyComponent(Ball);
    }
}

bool UJXRhythmPortalViews::SetPlayerInDestination(bool bInDestination)
{
    if (!bAligned || !IsReady()) return false;
    if (bPlayerInDestination == bInDestination) return true;
    bPlayerInDestination = bInDestination;
    SetLayerMainVisibility(RealityLayer, !bInDestination);
    SetLayerMainVisibility(DestinationLayer, bInDestination);
    SetCaptureLayer();
    UE_LOG(LogTemp, Display, TEXT("JX_RHYTHM_ALIGNED layer=%s level=%s boss=%s"),
        bInDestination ? TEXT("destination") : TEXT("reality"), *GetPathNameSafe(GetDestinationLevel()),
        *GetPathNameSafe(Boss.Get()));
    return true;
}

void UJXRhythmPortalViews::SetViewerPose(const FVector& Eye, const FVector& Forward)
{
    if (!bAligned || Eye.ContainsNaN() || Forward.ContainsNaN()) return;
    if (!ViewerEye.Equals(Eye, .20))
    {
        ViewerEye = Eye;
        ++SceneRevision;
    }
    ViewerForward = Forward.GetSafeNormal();
}

FVector UJXRhythmPortalViews::GetBattleBallOrigin(int32 Gate) const
{
    const AActor* Actor = Boss.Get();
    if (!Actor || !Views.IsValidIndex(Gate) || !Views[Gate].Portal.IsValid()) return FVector::ZeroVector;
    return GetBossReleasePoint(Actor->GetActorTransform(), BossPose.bHoldingBall ? BossPose.HeldBallLiftCm : 0.f);
}

FVector UJXRhythmPortalViews::GetPlannedBattleBallOrigin(int32 Gate) const
{
    if (!Boss.IsValid() || !Views.IsValidIndex(Gate) || !Views[Gate].Portal.IsValid()) return FVector::ZeroVector;
    const FVector Station = GetBossStation(Gate);
    const FVector ArenaDirection = (AlignedFrame.GetLocation() - Station).GetSafeNormal2D();
    const double Turn = ArenaDirection.Rotation().Yaw - TowardArena.Rotation().Yaw;
    FTransform AtStation = BossInitialTransform;
    AtStation.SetLocation(Station);
    AtStation.SetRotation(FQuat(FVector::UpVector, FMath::DegreesToRadians(Turn)) * BossInitialTransform.GetRotation());
    return GetBossReleasePoint(AtStation, 0.f);
}

FVector UJXRhythmPortalViews::GetBossReleasePoint(const FTransform& Transform, float LiftCm) const
{
    const FVector ArenaDirection = (AlignedFrame.GetLocation() - Transform.GetLocation()).GetSafeNormal2D();
    return Transform.TransformPosition(MarkerAnchor) + ArenaDirection * 10. + FVector::UpVector * LiftCm;
}

FVector UJXRhythmPortalViews::GetBossStation(int32 Gate) const
{
    const AJXPortal* Portal = Views.IsValidIndex(Gate) ? Views[Gate].Portal.Get() : nullptr;
    if (!Portal) return BossInitialTransform.GetLocation();
    FVector Station = Portal->GetActorLocation() - Portal->GetActorForwardVector().GetSafeNormal2D() * BossStationDistanceCm;
    Station.Z = AlignedFrame.GetLocation().Z + FMath::Clamp(BossInitialTransform.GetLocation().Z - AlignedFrame.GetLocation().Z, 105., 188.);
    return Station;
}

USceneCaptureComponent2D* UJXRhythmPortalViews::GetCapture(const FJXRhythmPortalView& View) const
{
    return bAligned ? View.AlignedCapture.Get() : View.Preview ? View.Preview->GetCapture() : nullptr;
}

void UJXRhythmPortalViews::UpdateDesktopViewProjection()
{
    if (!bAligned || bMobileCaptureBudget || !AlignedApertureMaterial) return;
    const bool bNearPortal = Views.ContainsByPredicate([this](const FJXRhythmPortalView& View)
    {
        const AJXPortal* Portal = View.Portal.Get();
        return Portal && FMath::Abs(FVector::DotProduct(Portal->GetActorLocation() - ViewerEye,
            Portal->GetActorForwardVector())) < DesktopViewportCropDepthCm;
    });
    if (!bNearPortal)
    {
        if (DesktopViewProjection.IsSet()) ++SceneRevision;
        DesktopViewProjection.Reset();
        return;
    }
    const APlayerController* Player = GetWorld()->GetFirstPlayerController();
    const ULocalPlayer* LocalPlayer = Player ? Player->GetLocalPlayer() : nullptr;
    FViewport* Viewport = LocalPlayer && LocalPlayer->ViewportClient ? LocalPlayer->ViewportClient->Viewport : nullptr;
    FSceneViewProjectionData Data;
    if (!Viewport || GEngine->IsStereoscopic3D(Viewport) || !LocalPlayer->GetProjectionData(Viewport, Data))
    {
        if (DesktopViewProjection.IsSet()) ++SceneRevision;
        DesktopViewProjection.Reset();
        return;
    }
    const FMatrix NewProjection = Data.ComputeViewProjectionMatrix();
    if (!DesktopViewProjection.IsSet() || !DesktopViewProjection->Equals(NewProjection, .001)) ++SceneRevision;
    DesktopViewProjection = NewProjection;
    DesktopViewOrigin = Data.ViewOrigin;
}

bool UJXRhythmPortalViews::ConfigureAlignedProjection(FJXRhythmPortalView& View)
{
    const AJXPortal* Portal = View.Portal.Get();
    UStaticMeshComponent* Aperture = Portal ? Portal->DoorVisual.Get() : nullptr;
    if (!Aperture || !Aperture->GetStaticMesh() || !View.AlignedCapture) return false;
    const FTransform Transform = Aperture->GetComponentTransform();
    const FBox MeshBounds = Aperture->GetStaticMesh()->GetBoundingBox();
    const FVector Center = Transform.TransformPosition(MeshBounds.GetCenter());
    const FVector Up = Transform.GetRotation().RotateVector(FVector::ForwardVector);
    FVector Right = -Transform.GetRotation().RotateVector(FVector::RightVector);
    FVector Direction = FVector::CrossProduct(Right, Up).GetSafeNormal();
    const FVector Eye = DesktopViewProjection.IsSet() ? DesktopViewOrigin : ViewerEye;
    const bool bBack = FVector::DotProduct(Center - Eye, Direction) < 0.;
    if (bBack)
    {
        Right = -Right;
        Direction = -Direction;
    }
    const FVector TargetScale = View.OriginalApertureScale * FVector(1., bBack ? -1. : 1., 1.);
    if (!Aperture->GetRelativeScale3D().Equals(TargetScale)) Aperture->SetRelativeScale3D(TargetScale);
    const double Width = MeshBounds.GetSize().Y * FMath::Abs(Transform.GetScale3D().Y);
    const double Height = MeshBounds.GetSize().X * FMath::Abs(Transform.GetScale3D().X);
    if (Width < 1. || Height < 1.) return false;

    const double ActualDistance = FVector::DotProduct(Center - Eye, Direction);
    const double Distance = FMath::Max(ActualDistance, MinimumProjectionDistanceCm);
    const FVector EffectiveEye = Eye - Direction * (Distance - ActualDistance);
    const FBox2D Crop = DesktopViewProjection.IsSet() && ActualDistance < DesktopViewportCropDepthCm
        ? VisibleApertureUVs(*DesktopViewProjection, Center, Right * Width, -Up * Height)
        : FBox2D(FVector2D::ZeroVector, FVector2D(1., 1.));
    const FVector2D Size = Crop.GetSize();
    const FVector2D Mid = Crop.GetCenter();
    const FVector CaptureCenter = Center + Right * (Width * (Mid.X - .5)) + Up * (Height * (.5 - Mid.Y));
    const double CaptureWidth = Width * Size.X;
    const double CaptureHeight = Height * Size.Y;
    const FVector Offset = CaptureCenter - EffectiveEye;
    const double HorizontalOffset = FVector::DotProduct(Offset, Right);
    const double VerticalOffset = FVector::DotProduct(Offset, Up);
    // The camera faces the doorway plane directly. Its reversed-Z near plane clips
    // at the doorway without requiring the global clip-plane shader permutation.
    View.AlignedCapture->SetWorldLocationAndRotation(EffectiveEye, FRotationMatrix::MakeFromXZ(Direction, Up).Rotator());
    View.AlignedCapture->bUseCustomProjectionMatrix = true;
    View.AlignedCapture->CustomProjectionMatrix = FMatrix(
        FPlane(2. * Distance / CaptureWidth, 0., 0., 0.),
        FPlane(0., 2. * Distance / CaptureHeight, 0., 0.),
        FPlane(-2. * HorizontalOffset / CaptureWidth, -2. * VerticalOffset / CaptureHeight, 0., 1.),
        FPlane(0., 0., FMath::Max(1., Distance - .8), 0.));
    if (AlignedApertureMaterial)
        View.Material->SetVectorParameterValue(PortalUVScaleBiasParameter,
            FLinearColor(1. / Size.X, 1. / Size.Y, -Crop.Min.X / Size.X, -Crop.Min.Y / Size.Y));
    return true;
}

void UJXRhythmPortalViews::ApplyPortal(int32 ViewIndex, AJXPortal* Portal)
{
    if (!Views.IsValidIndex(ViewIndex) || (Portal && !IsValid(Portal->DoorVisual))) return;
    FJXRhythmPortalView& View = Views[ViewIndex];
    if (View.Portal.Get() == Portal) return;
    RestorePortal(View);
    View.Portal = Portal;
    if (Portal)
    {
        View.PreviousMaterial = Portal->DoorVisual->GetMaterial(0);
        View.bPreviousVisibility = Portal->DoorVisual->IsVisible();
        View.bPreviousCastShadow = Portal->DoorVisual->CastShadow;
        if (bAligned) Portal->DoorVisual->SetCastShadow(false);
        View.OriginalApertureScale = Portal->DoorVisual->GetRelativeScale3D();
        View.Rim = Portal->PortalColor * 2.5f;
    }
    if (bReady && View.CaptureRequests > 0) BindPortalMaterial(View);
    View.CapturedRevision = 0;
}

void UJXRhythmPortalViews::SetRim(int32 ViewIndex, const FLinearColor& Color)
{
    if (!Views.IsValidIndex(ViewIndex)) return;
    FJXRhythmPortalView& View = Views[ViewIndex];
    if (View.Rim == Color) return;
    View.Rim = Color;
    View.Material->SetVectorParameterValue(PortalRimParameter, Color);
}

void UJXRhythmPortalViews::BindPortalMaterial(FJXRhythmPortalView& View)
{
    if (AJXPortal* Portal = View.Portal.Get())
    {
        View.Material->SetVectorParameterValue(PortalRimParameter, View.Rim);
        Portal->DoorVisual->SetMaterial(0, View.Material);
        Portal->DoorVisual->SetVisibility(true);
    }
}

void UJXRhythmPortalViews::RestorePortal(FJXRhythmPortalView& View)
{
    if (const AJXPortal* Portal = View.Portal.Get(); IsValid(Portal) && IsValid(Portal->DoorVisual))
    {
        if (bAligned)
        {
            Portal->DoorVisual->SetRelativeScale3D(View.OriginalApertureScale);
            Portal->DoorVisual->SetCastShadow(View.bPreviousCastShadow);
        }
        if (Portal->DoorVisual->GetMaterial(0) == View.Material)
        {
            Portal->DoorVisual->SetMaterial(0, View.PreviousMaterial);
            Portal->DoorVisual->SetVisibility(View.bPreviousVisibility);
        }
    }
    View.Portal.Reset();
    View.PreviousMaterial = nullptr;
}

bool UJXRhythmPortalViews::FinishAlignedLoad()
{
    ULevel* Destination = GetDestinationLevel();
    if (!Destination) return false;
    if (!bAlignedLevelPrepared)
    {
        ULevel* Reality = RealityLevel.Get();
        if (!Reality)
        {
            bFailed = true;
            return false;
        }
        const double Floor = FindAuthoredFloor(*Destination, FName(*LoadedDestination.GetAssetName()));
        AlignedStream->LevelTransform = FTransform(FVector(0., 0., -Floor)) * AlignedFrame;
        if (FName(*LoadedDestination.GetAssetName()) == CityMap)
        {
            AJXCityHandPhase* CityPhase = nullptr;
            for (AActor* Actor : Destination->Actors)
                if ((CityPhase = Cast<AJXCityHandPhase>(Actor))) break;
            if (CityPhase) CityPhase->ResolveBoss(false);
        }
        GatherLayer(Reality, RealityLayer, false);
        GatherLayer(Destination, DestinationLayer, true);
        bAlignedLevelPrepared = true;
        AlignedStream->SetShouldBeVisible(true);
        return false;
    }
    if (!AlignedStream->IsLevelVisible()) return false;
    if (!FinishLoad())
    {
        bFailed = true;
        return false;
    }
    const auto TrackEffect = [this](UPrimitiveComponent* Primitive)
    {
        if (!IsValid(Primitive)) return;
        DestinationLayer.Primitives.Add(Primitive);
        DestinationLayer.CaptureOnly.Add(Primitive->bVisibleInSceneCaptureOnly);
    };
    TrackEffect(BossMarker);
    for (UStaticMeshComponent* Effect : ImpactPieces) TrackEffect(Effect);
    for (UStaticMeshComponent* Shell : ShellParts) TrackEffect(Shell);
    SetLayerMainVisibility(DestinationLayer, false);
    SetCaptureLayer();
    UE_LOG(LogTemp, Display,
        TEXT("JX_RHYTHM_ALIGNED ready level=%s boss=%s targets=%d reality-primitives=%d destination-primitives=%d"),
        *Destination->GetPathName(), *GetPathNameSafe(Boss.Get()), Views.Num(), RealityLayer.Primitives.Num(),
        DestinationLayer.Primitives.Num());
    return true;
}

bool UJXRhythmPortalViews::FinishLoad()
{
    UWorld* DestinationWorld = bAligned ? GetWorld() : Views[0].Preview->GetPreviewWorld();
    ULevel* AlignedLevel = GetDestinationLevel();
    if (!bAligned && FName(*LoadedDestination.GetAssetName()) == CityMap)
    {
        TActorIterator<AJXCityHandPhase> CityPhase(DestinationWorld);
        if (CityPhase) CityPhase->ResolveBoss(false);
    }
    ABWBallEmitter* ChosenBoss = nullptr;
    for (TActorIterator<ABWBallEmitter> It(DestinationWorld); It; ++It)
    {
        if (bAligned && It->GetLevel() != AlignedLevel) continue;
        if (!LoadedBossName.IsNone() && It->GetFName() != LoadedBossName) continue;
        if (ChosenBoss)
        {
            UE_LOG(LogTemp, Warning, TEXT("JX_RHYTHM_VIEWS ambiguous Boss for %s"), *LoadedDestination.GetAssetName());
            return false;
        }
        ChosenBoss = *It;
    }
    if (!ChosenBoss)
    {
        UE_LOG(LogTemp, Warning, TEXT("JX_RHYTHM_VIEWS missing Boss '%s' in %s"),
            *LoadedBossName.ToString(), *LoadedDestination.GetAssetName());
        return false;
    }
    for (const FJXRhythmPortalView& View : Views)
    {
        if (!ensure(GetCapture(View) && GetCapture(View)->GetWorld() == DestinationWorld)) return false;
    }

    Boss = ChosenBoss;
    BossInitialTransform = ChosenBoss->GetActorTransform();
    const FVector ArenaOrigin = bAligned ? AlignedFrame.GetLocation() : FVector::ZeroVector;
    const FVector ArenaDirection = (ArenaOrigin - BossInitialTransform.GetLocation()).GetSafeNormal2D();
    TowardArena = ArenaDirection.IsNearlyZero() ? -FVector::ForwardVector : ArenaDirection;
    BuildGuardianShell(*ChosenBoss);

    FBox MeshBounds(ForceInit);
    if (!ShellParts.IsEmpty())
    {
        for (const UStaticMeshComponent* Shell : ShellParts)
            MeshBounds += Shell->Bounds.GetBox();
    }
    else
    {
        const TInlineComponentArray<UMeshComponent*> Meshes(ChosenBoss);
        for (const UMeshComponent* Mesh : Meshes)
        {
            if (IsValid(Mesh) && Mesh != ChosenBoss->HealthBar.Get() && Mesh->IsVisible())
                MeshBounds += Mesh->Bounds.GetBox();
        }
    }
    const FVector Focus = MeshBounds.IsValid ? MeshBounds.GetCenter() : ChosenBoss->GetActorLocation();
    const double Radius = MeshBounds.IsValid ? MeshBounds.GetExtent().GetAbsMax() : 60.;
    const double CameraDistance = FMath::Max(240., Radius * 3.35);
    UE_LOG(LogTemp, Display, TEXT("JX_RHYTHM_VIEWS render budget mode=%s targets=%d resolution=%dx%d"),
        bMobileCaptureBudget ? TEXT("mobile") : TEXT("desktop"), Views.Num(), Views[0].Target->SizeX, Views[0].Target->SizeY);

    for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
    {
        FJXRhythmPortalView& View = Views[ViewIndex];
        USceneCaptureComponent2D* Capture = GetCapture(View);
        const double CameraYaw = Views.Num() == 1 ? 0. : (ViewIndex - 1) * SideViewDegrees;
        const FVector Position = Focus + TowardArena.RotateAngleAxis(CameraYaw, FVector::UpVector) * CameraDistance
            + FVector::UpVector * CameraDistance * .12;
        if (bAligned)
        {
            if (!ConfigureAlignedProjection(View)) return false;
            UE_LOG(LogTemp, Display,
                TEXT("JX_RHYTHM_ALIGNED projection gate=%d eye=%s near=%.2f boss=%s"),
                ViewIndex, *Capture->GetComponentLocation().ToCompactString(),
                Capture->CustomProjectionMatrix.M[3][2], *ChosenBoss->GetPathName());
        }
        else
        {
            Capture->SetWorldLocationAndRotation(Position, (Focus - Position).Rotation());
            Capture->FOVAngle = 58.f;
            const double TransferDepth = CameraDistance * .52;
            View.TransferPoint = Position + Capture->GetForwardVector() * TransferDepth;
            if (const AJXPortal* Gate = View.Portal.Get())
            {
                const double FrustumWidth = 2.0 * TransferDepth * FMath::Tan(FMath::DegreesToRadians(29.0));
                const double GateWidth = FMath::Max(40.0, 180.0 * FMath::Abs(Gate->GetActorScale3D().Y));
                View.TransferScale = FMath::Clamp(static_cast<float>(.145 * FrustumWidth / GateWidth), .11f, .30f);
            }
        }
        if (!bAligned)
        {
            Capture->PostProcessBlendWeight = 1.f;
            Capture->PostProcessSettings.bOverride_AutoExposureMethod = true;
            Capture->PostProcessSettings.AutoExposureMethod = AEM_Manual;
            Capture->PostProcessSettings.bOverride_AutoExposureBias = true;
            Capture->PostProcessSettings.AutoExposureBias = 0.f;
            Capture->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
            Capture->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure = false;
        }
        Capture->ShowFlags.SetMotionBlur(false);
        Capture->bUseRayTracingIfEnabled = false;
        if (bMobileCaptureBudget)
        {
            Capture->LODDistanceFactor = 1.25f;
            Capture->ShowFlags.SetDynamicShadows(false);
            Capture->ShowFlags.SetAmbientOcclusion(false);
            Capture->ShowFlags.SetScreenSpaceReflections(false);
            Capture->ShowFlags.SetCloud(false);
        }
        if (ChosenBoss->HealthBar) Capture->HiddenComponents.Add(ChosenBoss->HealthBar.Get());
        if (!bAligned)
            UE_LOG(LogTemp, Display, TEXT("JX_RHYTHM_VIEWS gate=%d yaw=%+.1f destination=%s boss=%s camera=%s transfer=%s"),
                ViewIndex, CameraYaw, *LoadedDestination.GetAssetName(), *ChosenBoss->GetPathName(),
                *Position.ToCompactString(), *View.TransferPoint.ToCompactString());
    }

    const FName Theme(*LoadedDestination.GetAssetName());
    // Contrast the exposed core with the worlds’ environment lighting and the blue ball.
    ActiveCoreMaterial = CoreMaterials.FindRef(Theme == GroveMap ? CityMap : GroveMap);
    if (CoreMesh)
    {
        CoreScale = static_cast<float>(FMath::Clamp(Radius * .002, .16, .32));
        const auto MakeMarker = [this, ChosenBoss]()
        {
            UStaticMeshComponent* Marker = NewObject<UStaticMeshComponent>(ChosenBoss, NAME_None, RF_Transient);
            Marker->SetStaticMesh(CoreMesh);
            Marker->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Marker->SetCastShadow(false);
            Marker->SetupAttachment(ChosenBoss->GetRootComponent());
            Marker->SetAbsolute(false, false, true);
            Marker->SetVisibility(false);
            Marker->RegisterComponent();
            return Marker;
        };
        BossMarker = MakeMarker();
        if (Views.Num() > 1)
        {
            for (int32 Index = 0; Index < 4; ++Index) ImpactPieces.Add(MakeMarker());
        }
        FVector MarkerPosition = Focus + TowardArena * (bGroveShell ? 24. : 31.);
        if (ShellParts.IsEmpty() && ChosenBoss->Muzzle)
        {
            const FVector Muzzle = ChosenBoss->Muzzle->GetComponentLocation();
            const double MuzzleDistance = FVector::DotProduct(Muzzle - Focus, TowardArena);
            MarkerPosition = Muzzle + TowardArena * (FMath::Min(MuzzleDistance + 14., Radius) - MuzzleDistance);
            MarkerPosition.Z = FMath::Lerp(Focus.Z, Muzzle.Z, .45);
        }
        MarkerAnchor = BossInitialTransform.InverseTransformPosition(MarkerPosition);
    }

    UpdateBossPose();
    return true;
}

void UJXRhythmPortalViews::BuildGuardianShell(ABWBallEmitter& Guardian)
{
    const FName Theme(*LoadedDestination.GetAssetName());
    bGroveShell = Theme == GroveMap;
    UStaticMesh* ShellMesh = bGroveShell ? GroveShellMesh.Get() : (Theme == AstralMap ? AstralShellMesh.Get() : nullptr);
    if (!ShellMesh || !Guardian.Visual) return;

    for (int32 Index = 0; Index < 2; ++Index)
    {
        UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(&Guardian, NAME_None, RF_Transient);
        Part->SetStaticMesh(ShellMesh);
        if (Theme == AstralMap && ShellMesh->GetStaticMaterials().IsValidIndex(1))
            Part->SetMaterial(1, CoreMaterials.FindRef(AstralMap));
        Part->SetMobility(EComponentMobility::Movable);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetCastShadow(false);
        Part->SetupAttachment(Guardian.GetRootComponent());
        Part->SetAbsolute(false, false, true);
        Part->RegisterComponent();
        ShellParts.Add(Part);
    }
    bPreviousBossVisual = Guardian.Visual->IsVisible();
    Guardian.Visual->SetVisibility(false);
    ParentScaleReciprocal = FTransform::GetSafeScaleReciprocal(BossInitialTransform.GetScale3D());
    UpdateGuardianShell();
    UE_LOG(LogTemp, Display, TEXT("JX_RHYTHM_VIEWS guardian skin world=%s mesh=%s parts=%d"),
        *Theme.ToString(), *ShellMesh->GetPathName(), ShellParts.Num());
}

void UJXRhythmPortalViews::UpdateGuardianShell()
{
    const double Anticipation = FMath::Abs(BossPose.Windup);
    const double Open = BossPose.bCoreExposed ? 1. : (BossPose.bHoldingBall ? .22 : 0.);
    for (int32 Index = 0; Index < ShellParts.Num(); ++Index)
    {
        UStaticMeshComponent* Part = ShellParts[Index];
        const FBoxSphereBounds Bounds = Part->GetStaticMesh()->GetBounds();
        const double Side = Index == 0 ? 1. : -1.;
        // Both source meshes are planar. Turn their wide axis into the face of the Guardian.
        const double MeshYaw = Bounds.BoxExtent.X > Bounds.BoxExtent.Y ? 90. : 0.;
        const double Fit = (Index == 0 ? 76. : 61.) / FMath::Max(1., Bounds.BoxExtent.GetAbsMax());
        const double Swing = bGroveShell ? 7. : 13.;
        const double Separation = bGroveShell ? 21. : 10.;
        const FVector Center(-5. + Anticipation * 8., Side * Open * Separation,
            bGroveShell ? Side * (29. + Open * 16.) : Side * Open * 4.);
        const FRotator Rotation(
            Side * (Open * 19. + Anticipation * Swing),
            MeshYaw + BossPose.Windup * Swing + Side * Open * 14.,
            bGroveShell ? (Index == 0 ? 0. : 180.) : Side * (13. + BossPose.GatePosition * 25.9 + Open * 30.));
        const FVector PivotOffset = Rotation.RotateVector(Bounds.Origin * Fit);
        Part->SetRelativeLocationAndRotation((Center - PivotOffset) * ParentScaleReciprocal, Rotation);
        Part->SetWorldScale3D(FVector(Fit));
    }
}

void UJXRhythmPortalViews::SetBossPose(const FJXRhythmBossPose& Pose, UMaterialInterface* BallMaterial)
{
    const UMaterialInterface* ActiveBallMaterial = Pose.bHoldingBall ? BallMaterial : nullptr;
    if (BossPose.bCoreExposed == Pose.bCoreExposed && BossPose.bDefeated == Pose.bDefeated
        && BossPose.bHoldingBall == Pose.bHoldingBall && HeldBallMaterial == ActiveBallMaterial
        && FMath::IsNearlyEqual(BossPose.GatePosition, Pose.GatePosition, .008f)
        && FMath::IsNearlyEqual(BossPose.Windup, Pose.Windup, .008f)
        && FMath::IsNearlyEqual(BossPose.RecoilCm, Pose.RecoilCm, .05f)
        && FMath::IsNearlyEqual(BossPose.HeldBallLiftCm, Pose.HeldBallLiftCm, .05f)
        && BossPose.TransferGate == Pose.TransferGate
        && FMath::IsNearlyEqual(BossPose.TransferBlend, Pose.TransferBlend, .003f)
        && BossPose.FromGate == Pose.FromGate && BossPose.ToGate == Pose.ToGate
        && FMath::IsNearlyEqual(BossPose.TravelAlpha, Pose.TravelAlpha, .001f)
        && FMath::IsNearlyEqual(BossPose.ArmorPulse, Pose.ArmorPulse, .008f)
        && FMath::IsNearlyEqual(BossPose.CoreBreak, Pose.CoreBreak, .008f)
        && FMath::IsNearlyEqual(BossPose.ResponseStrength, Pose.ResponseStrength, .008f))
        return;

    BossPose = Pose;
    HeldBallMaterial = BossPose.bHoldingBall ? BallMaterial : nullptr;
    if (bReady) UpdateBossPose();
}

void UJXRhythmPortalViews::UpdateBossPose()
{
    if (AActor* Actor = Boss.Get())
    {
        const double Anticipation = FMath::Abs(BossPose.Windup);
        const double ArmorShake = FMath::Sin((1.f - BossPose.ArmorPulse) * 13.f)
            * 9. * BossPose.ArmorPulse * BossPose.ResponseStrength;
        const double BreakPitch = BossPose.CoreBreak >= 0.f ? -13. * (1. - BossPose.CoreBreak) * BossPose.ResponseStrength : 0.;
        const double DefeatTilt = bGroveShell ? -22. : -14.;
        const double Pitch = (BossPose.bDefeated ? DefeatTilt : 0.) - Anticipation * 7. + BreakPitch
            - FMath::Min(BossPose.RecoilCm * .18, 7.);
        const double Roll = BossPose.Windup * (bGroveShell ? 4. : 8.) + ArmorShake
            + (BossPose.bDefeated && !ShellParts.IsEmpty() ? 12. : 0.);
        FQuat Rotation = BossInitialTransform.GetRotation()
            * FRotator(Pitch, BossPose.GatePosition * SideViewDegrees, Roll).Quaternion();
        FVector Position = BossInitialTransform.GetLocation() + TowardArena * (Anticipation * 12. - BossPose.RecoilCm)
            + FVector::CrossProduct(FVector::UpVector, TowardArena) * (BossPose.GatePosition * 58.)
            - FVector(0., 0., BossPose.bDefeated ? 12. : Anticipation * 8.);
        FVector CurrentArenaDirection = TowardArena;
        if (bAligned)
        {
            const int32 From = Views.IsValidIndex(BossPose.FromGate) ? BossPose.FromGate
                : FMath::Clamp(FMath::RoundToInt(BossPose.GatePosition) + 1, 0, Views.Num() - 1);
            const int32 To = Views.IsValidIndex(BossPose.ToGate) ? BossPose.ToGate : From;
            const float TravelAlpha = FMath::Clamp(BossPose.TravelAlpha, 0.f, 1.f);
            const FVector Arena = AlignedFrame.GetLocation();
            const FVector FromOffset = GetBossStation(From) - Arena;
            const FVector ToOffset = GetBossStation(To) - Arena;
            double Sweep = FMath::FindDeltaAngleDegrees(FromOffset.Rotation().Yaw, ToOffset.Rotation().Yaw);
            // Keep opposite-door carries on the outside of the arena, via the front arc.
            if (FMath::IsNearlyEqual(FMath::Abs(Sweep), 180.0, 0.01)) Sweep = From < To ? 180.0 : -180.0;
            const FVector Orbit = FromOffset.GetSafeNormal2D().RotateAngleAxis(Sweep * TravelAlpha, FVector::UpVector);
            const FVector Station = Arena + Orbit * FMath::Lerp(FromOffset.Size2D(), ToOffset.Size2D(), TravelAlpha)
                + FVector(0., 0., FMath::Lerp(FromOffset.Z, ToOffset.Z, TravelAlpha));
            CurrentArenaDirection = (AlignedFrame.GetLocation() - Station).GetSafeNormal2D();
            if (CurrentArenaDirection.IsNearlyZero()) CurrentArenaDirection = TowardArena;
            const double Turn = CurrentArenaDirection.Rotation().Yaw - TowardArena.Rotation().Yaw;
            Rotation = FQuat(FVector::UpVector, FMath::DegreesToRadians(Turn)) * BossInitialTransform.GetRotation()
                * FRotator(Pitch, 0., Roll).Quaternion();
            Position = Station + CurrentArenaDirection * (Anticipation * 12. - BossPose.RecoilCm)
                - FVector(0., 0., BossPose.bDefeated ? 12. : Anticipation * 8.);
        }
        Actor->SetActorLocationAndRotation(Position, Rotation, false, nullptr, ETeleportType::TeleportPhysics);
        UpdateGuardianShell();
        if (BossMarker)
        {
            const FVector CorePosition = Actor->GetActorTransform().TransformPosition(MarkerAnchor);
            const FVector BallOffset = BossPose.bHoldingBall
                ? CurrentArenaDirection * 10. + FVector::UpVector * BossPose.HeldBallLiftCm : FVector::ZeroVector;
            FVector MarkerPosition = bAligned && BossPose.bHoldingBall
                ? GetBossReleasePoint(Actor->GetActorTransform(), BossPose.HeldBallLiftCm) : CorePosition + BallOffset;
            float MarkerScale = BossPose.bHoldingBall ? .145f : CoreScale;
            if (!bAligned && BossPose.bHoldingBall && Views.IsValidIndex(BossPose.TransferGate) && BossPose.TransferBlend > 0.f)
            {
                const FJXRhythmPortalView& Exit = Views[BossPose.TransferGate];
                MarkerPosition = FMath::Lerp(MarkerPosition, Exit.TransferPoint, BossPose.TransferBlend);
                MarkerScale = FMath::Lerp(MarkerScale, Exit.TransferScale, BossPose.TransferBlend);
            }
            BossMarker->SetWorldLocation(MarkerPosition);
            BossMarker->SetVisibility((BossPose.bCoreExposed || BossPose.bHoldingBall) && !BossPose.bDefeated);
            BossMarker->SetMaterial(0, BossPose.bHoldingBall ? HeldBallMaterial.Get() : ActiveCoreMaterial.Get());
            BossMarker->SetWorldScale3D(FVector(MarkerScale));
            UpdateImpactGeometry(CorePosition);
        }
        ++SceneRevision;
    }
}

void UJXRhythmPortalViews::UpdateImpactGeometry(const FVector& CorePosition)
{
    const bool bShowCoreBreak = BossPose.CoreBreak >= 0.f && BossPose.ResponseStrength > .02f;
    const FVector Right = FVector::CrossProduct(FVector::UpVector, TowardArena).GetSafeNormal();
    const double Spread = bShowCoreBreak ? FMath::InterpEaseOut(0., 1., static_cast<double>(BossPose.CoreBreak), 2.0) : 0.;
    for (int32 Index = 0; Index < ImpactPieces.Num(); ++Index)
    {
        UStaticMeshComponent* Piece = ImpactPieces[Index];
        Piece->SetVisibility(bShowCoreBreak);
        if (!bShowCoreBreak) continue;

        const FVector Direction = Right * (Index % 2 == 0 ? .8 : -.8)
            + FVector::UpVector * (Index < 2 ? .6 : -.6);
        Piece->SetMaterial(0, ActiveCoreMaterial);
        Piece->SetWorldLocation(CorePosition + Direction * (8. + Spread * 37.) * BossPose.ResponseStrength
            + TowardArena * (8. + Spread * 10.));
        Piece->SetWorldRotation(FRotationMatrix::MakeFromX(Direction).Rotator());
        const double Size = (.022 + .092 * (1. - BossPose.CoreBreak)) * BossPose.ResponseStrength;
        Piece->SetWorldScale3D(FVector(Size * 1.6, Size * .66, Size * .75));
    }
}

void UJXRhythmPortalViews::PrioritizeTransferView(int32 Gate)
{
    if (Views.IsValidIndex(Gate))
    {
        PriorityTransferView = Gate;
        Views[Gate].SecondsUntilCapture = 0.f;
    }
}

void UJXRhythmPortalViews::CaptureViews(float DeltaTime)
{
    UpdateDesktopViewProjection();
    for (FJXRhythmPortalView& View : Views) View.SecondsUntilCapture -= DeltaTime;
    if (const UPrimitiveComponent* Ball = BattleFlightPrimitive.Get();
        Ball && Ball->IsVisible() && bBattleFlightInDestination != bPlayerInDestination)
    {
        const FVector Position = Ball->GetComponentLocation();
        if (!Position.Equals(PreviousBattleFlightPosition, .10))
        {
            PreviousBattleFlightPosition = Position;
            ++SceneRevision;
        }
    }

    const APlayerController* Player = bMobileCaptureBudget ? GetWorld()->GetFirstPlayerController() : nullptr;
    const APlayerCameraManager* Camera = Player ? Player->PlayerCameraManager : nullptr;
    const int32 StartView = Views.IsValidIndex(PriorityTransferView) ? PriorityTransferView : NextCaptureView;
    bool bCaptureEnvironmentActive = false;
    const FLayer& MainLayer = bPlayerInDestination ? DestinationLayer : RealityLayer;
    const FLayer& CaptureLayer = bPlayerInDestination ? RealityLayer : DestinationLayer;
    for (int32 Offset = 0; Offset < Views.Num(); ++Offset)
    {
        const int32 Index = (StartView + Offset) % Views.Num();
        FJXRhythmPortalView& View = Views[Index];
        const AJXPortal* Portal = View.Portal.Get();
        if (!Portal || Portal->IsHidden() || View.CapturedRevision == SceneRevision || View.SecondsUntilCapture > 0.f)
            continue;
        // Always fill each target once. Later, leave a moving view pending while it is well outside the player's view.
        if ((bAligned || Camera) && bMobileCaptureBudget && View.CaptureRequests > 0 && Index != PriorityTransferView)
        {
            const FVector Eye = bAligned ? ViewerEye : Camera->GetCameraLocation();
            const FVector Forward = bAligned ? ViewerForward : Camera->GetCameraRotation().Vector();
            const FVector GateDirection = (Portal->GetActorLocation() - Eye).GetSafeNormal();
            if (FVector::DotProduct(Forward, GateDirection) < MobileCaptureFacing)
                continue;
        }
        USceneCaptureComponent2D* Capture = GetCapture(View);
        if (!Capture || (bAligned && !ConfigureAlignedProjection(View))) continue;
        // Immediate captures flush component render-state changes before enqueuing their views.
        // Switch only the environment for this capture batch, then restore the gameplay view's environment.
        if (bAligned && !bCaptureEnvironmentActive)
        {
            SetLayerEnvironmentVisibility(MainLayer, false);
            SetLayerEnvironmentVisibility(CaptureLayer, true);
            bCaptureEnvironmentActive = true;
        }
        Capture->CaptureScene();
        if (View.CaptureRequests == 0) BindPortalMaterial(View);
        ++View.CaptureRequests;
        View.CapturedRevision = SceneRevision;
        if (Index == PriorityTransferView) PriorityTransferView = INDEX_NONE;
        View.SecondsUntilCapture = bMobileCaptureBudget ? MobileCaptureInterval : DesktopCaptureInterval;
        if (!bMobileCaptureBudget) continue;
        // Keep at most one remote capture per frame on mobile.
        NextCaptureView = (Index + 1) % Views.Num();
        break;
    }
    if (bCaptureEnvironmentActive)
    {
        SetLayerEnvironmentVisibility(CaptureLayer, false);
        SetLayerEnvironmentVisibility(MainLayer, true);
    }
}

void UJXRhythmPortalViews::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    if (Views.IsEmpty()) return;
    if (!bReady)
    {
        if (bAligned)
        {
            bFailed = !IsValid(AlignedStream) ||
                AlignedStream->GetLevelStreamingState() == ELevelStreamingState::FailedToLoad;
            if (!bFailed) bReady = FinishAlignedLoad();
        }
        else
        {
            bool bAllReady = true;
            for (const FJXRhythmPortalView& View : Views)
            {
                bFailed |= View.Preview->HasFailed();
                bAllReady &= View.Preview->IsReady();
            }
            if (bAllReady)
            {
                bReady = FinishLoad();
                bFailed = !bReady;
            }
        }
        if (bFailed)
        {
            UE_LOG(LogTemp, Warning, TEXT("JX_RHYTHM_VIEWS load failed destination=%s"), *LoadedDestination.GetAssetName());
            Clear();
            bFailed = true;
            return;
        }
    }

    if (bReady) CaptureViews(DeltaTime);
}

int32 UJXRhythmPortalViews::GetCaptureRequestCount(int32 ViewIndex) const
{
    return Views.IsValidIndex(ViewIndex) ? Views[ViewIndex].CaptureRequests : 0;
}

void UJXRhythmPortalViews::Clear()
{
    SetComponentTickEnabled(false);
    SetBattleFlightPrimitive(nullptr, false);
    BattleFlightPrimitive.Reset();
    PreviousBattleFlightPosition = FVector::ZeroVector;
    bBattleFlightInDestination = false;
    bPreviousBattleFlightCaptureOnly = false;
    if (bPlayerInDestination) SetLayerMainVisibility(RealityLayer, true);
    if (bAlignedLevelPrepared) SetLayerMainVisibility(DestinationLayer, false);
    if (IsValid(BossMarker)) BossMarker->DestroyComponent();
    BossMarker = nullptr;
    for (UStaticMeshComponent* Piece : ImpactPieces)
        if (IsValid(Piece)) Piece->DestroyComponent();
    ImpactPieces.Reset();
    ActiveCoreMaterial = nullptr;
    HeldBallMaterial = nullptr;
    for (UStaticMeshComponent* Part : ShellParts)
        if (IsValid(Part)) Part->DestroyComponent();
    if (AActor* Actor = Boss.Get())
    {
        if (!ShellParts.IsEmpty())
        {
            if (ABWBallEmitter* Guardian = Cast<ABWBallEmitter>(Actor); Guardian && Guardian->Visual)
                Guardian->Visual->SetVisibility(bPreviousBossVisual);
        }
        Actor->SetActorTransform(BossInitialTransform, false, nullptr, ETeleportType::TeleportPhysics);
    }
    ShellParts.Reset();
    Boss.Reset();
    for (FJXRhythmPortalView& View : Views)
    {
        RestorePortal(View);
        if (IsValid(View.AlignedCapture)) View.AlignedCapture->DestroyComponent();
        if (IsValid(View.Preview))
        {
            View.Preview->Shutdown();
            View.Preview->DestroyComponent();
        }
    }
    Views.Reset();
    if (IsValid(AlignedStream))
    {
        AlignedStream->SetShouldBeVisible(false);
        AlignedStream->SetShouldBeLoaded(false);
        AlignedStream->SetIsRequestingUnloadAndRemoval(true);
    }
    AlignedStream = nullptr;
    RealityLevel.Reset();
    DesktopViewProjection.Reset();
    RealityLayer = {};
    DestinationLayer = {};
    LoadedDestination.Reset();
    LoadedBossName = NAME_None;
    BossPose = {};
    MarkerAnchor = FVector::ZeroVector;
    NextCaptureView = 0;
    PriorityTransferView = INDEX_NONE;
    SceneRevision = 1;
    bAligned = false;
    bAlignedLevelPrepared = false;
    bPlayerInDestination = false;
    bReady = false;
    bFailed = false;
}

void UJXRhythmPortalViews::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    Clear();
    Super::EndPlay(EndPlayReason);
}
