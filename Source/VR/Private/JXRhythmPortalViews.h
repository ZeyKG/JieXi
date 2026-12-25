#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "JXRhythmPortalViews.generated.h"

class AJXPortal;
class ABWBallEmitter;
class APostProcessVolume;
class ULevel;
class ULevelStreamingDynamic;
class UJXAuxiliaryPreviewComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UStaticMesh;
class UStaticMeshComponent;
class UTextureRenderTarget2D;
class UPrimitiveComponent;
class USceneCaptureComponent2D;
class USceneComponent;

struct FJXRhythmBossPose
{
    float GatePosition = 0.f;
    float Windup = 0.f;
    float RecoilCm = 0.f;
    float HeldBallLiftCm = 0.f;
    float TransferBlend = 0.f;
    int32 TransferGate = INDEX_NONE;
    float ArmorPulse = 0.f;
    float CoreBreak = -1.f;
    float ResponseStrength = 1.f;
    int32 FromGate = INDEX_NONE;
    int32 ToGate = INDEX_NONE;
    float TravelAlpha = 0.f;
    bool bCoreExposed = false;
    bool bDefeated = false;
    bool bHoldingBall = false;
};

USTRUCT()
struct FJXRhythmPortalView
{
    GENERATED_BODY()

    UPROPERTY(Transient) TObjectPtr<UJXAuxiliaryPreviewComponent> Preview;
    UPROPERTY(Transient) TObjectPtr<USceneCaptureComponent2D> AlignedCapture;
    UPROPERTY(Transient) TObjectPtr<UTextureRenderTarget2D> Target;
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Material;
    UPROPERTY(Transient) TObjectPtr<UMaterialInterface> PreviousMaterial;
    UPROPERTY(Transient) TWeakObjectPtr<AJXPortal> Portal;
    FLinearColor Rim = FLinearColor::White;
    bool bPreviousVisibility = false;
    bool bPreviousCastShadow = false;
    int32 CaptureRequests = 0;
    uint32 CapturedRevision = 0;
    float SecondsUntilCapture = 0.f;
    FVector TransferPoint = FVector::ZeroVector;
    float TransferScale = .145f;
    FVector OriginalApertureScale = FVector::OneVector;
};

/** One destination scene and Boss with an independent camera for each displayed door. */
UCLASS()
class UJXRhythmPortalViews : public UActorComponent
{
    GENERATED_BODY()

public:
    UJXRhythmPortalViews();
    bool Load(const TSoftObjectPtr<UWorld>& Destination, FName BossActorName, int32 ViewCount, float SideDegrees);
    bool LoadAligned(const TSoftObjectPtr<UWorld>& Destination, FName BossActorName, ULevel* RealityLevel,
        const FTransform& StageFloorFrame, int32 ViewCount = 3);
    bool SetPlayerInDestination(bool bInDestination);
    bool IsPlayerInDestination() const { return bPlayerInDestination; }
    void SetViewerPose(const FVector& Eye, const FVector& Forward);
    FVector GetBattleBallOrigin(int32 Gate) const;
    FVector GetPlannedBattleBallOrigin(int32 Gate) const;
    void SetBattleFlightPrimitive(UPrimitiveComponent* Ball, bool bInDestinationLayer);
    ULevel* GetDestinationLevel() const;
    void PrioritizeTransferView(int32 Gate);
    void ApplyPortal(int32 ViewIndex, AJXPortal* Portal);
    void SetRim(int32 ViewIndex, const FLinearColor& Color);
    void SetBossPose(const FJXRhythmBossPose& Pose, UMaterialInterface* BallMaterial = nullptr);
    void Clear();

    bool IsReady() const;
    bool HasFailed() const { return bFailed; }
    AActor* GetBossActor() const { return Boss.Get(); }
    int32 GetCaptureRequestCount(int32 ViewIndex) const;

    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    struct FLayer
    {
        TArray<TWeakObjectPtr<UPrimitiveComponent>> Primitives;
        TArray<bool> CaptureOnly;
        TArray<TWeakObjectPtr<USceneComponent>> Environment;
        TArray<bool> EnvironmentVisibility;
        TArray<TWeakObjectPtr<APostProcessVolume>> PostProcess;
        TArray<bool> PostProcessEnabled;
    };

    bool FinishAlignedLoad();
    void GatherLayer(ULevel* Level, FLayer& Layer, bool bPrepareDestination);
    void SetLayerMainVisibility(const FLayer& Layer, bool bMainVisible);
    void SetLayerEnvironmentVisibility(const FLayer& Layer, bool bVisible);
    void SetCaptureLayer();
    void UpdateBattleFlightVisibility();
    void UpdateDesktopViewProjection();
    bool ConfigureAlignedProjection(FJXRhythmPortalView& View);
    FVector GetBossStation(int32 Gate) const;
    FVector GetBossReleasePoint(const FTransform& Transform, float LiftCm) const;
    USceneCaptureComponent2D* GetCapture(const FJXRhythmPortalView& View) const;
    bool FinishLoad();
    void BuildGuardianShell(ABWBallEmitter& Guardian);
    void UpdateGuardianShell();
    void UpdateBossPose();
    void UpdateImpactGeometry(const FVector& CorePosition);
    void BindPortalMaterial(FJXRhythmPortalView& View);
    void RestorePortal(FJXRhythmPortalView& View);
    void CaptureViews(float DeltaTime);

    UPROPERTY() TObjectPtr<UMaterialInterface> ApertureMaterial;
    UPROPERTY() TObjectPtr<UMaterialInterface> AlignedApertureMaterial;
    UPROPERTY() TObjectPtr<UStaticMesh> CoreMesh;
    UPROPERTY() TObjectPtr<UStaticMesh> GroveShellMesh;
    UPROPERTY() TObjectPtr<UStaticMesh> AstralShellMesh;
    UPROPERTY() TMap<FName, TObjectPtr<UMaterialInterface>> CoreMaterials;
    UPROPERTY(Transient) TArray<FJXRhythmPortalView> Views;
    UPROPERTY(Transient) TObjectPtr<ULevelStreamingDynamic> AlignedStream;
    UPROPERTY(Transient) TWeakObjectPtr<ULevel> RealityLevel;
    UPROPERTY(Transient) TWeakObjectPtr<AActor> Boss;
    UPROPERTY(Transient) TWeakObjectPtr<UPrimitiveComponent> BattleFlightPrimitive;
    UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> BossMarker;
    UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> ShellParts;
    UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> ImpactPieces;
    UPROPERTY(Transient) TObjectPtr<UMaterialInterface> ActiveCoreMaterial;
    UPROPERTY(Transient) TObjectPtr<UMaterialInterface> HeldBallMaterial;
    TSoftObjectPtr<UWorld> LoadedDestination;
    FName LoadedBossName;
    FTransform BossInitialTransform;
    FTransform AlignedFrame;
    FVector ViewerEye = FVector::ZeroVector;
    FVector ViewerForward = FVector::ForwardVector;
    TOptional<FMatrix> DesktopViewProjection;
    FVector DesktopViewOrigin = FVector::ZeroVector;
    FVector PreviousBattleFlightPosition = FVector::ZeroVector;
    FLayer RealityLayer;
    FLayer DestinationLayer;
    FVector TowardArena = -FVector::ForwardVector;
    FVector ParentScaleReciprocal = FVector::OneVector;
    FVector MarkerAnchor = FVector::ZeroVector;
    FJXRhythmBossPose BossPose;
    float CoreScale = .28f;
    uint32 SceneRevision = 1;
    int32 NextCaptureView = 0;
    int32 PriorityTransferView = INDEX_NONE;
    float SideViewDegrees = 46.f;
    bool bMobileCaptureBudget = false;
    bool bAligned = false;
    bool bAlignedLevelPrepared = false;
    bool bPlayerInDestination = false;
    bool bBattleFlightInDestination = false;
    bool bPreviousBattleFlightCaptureOnly = false;
    bool bGroveShell = false;
    bool bPreviousBossVisual = true;
    bool bReady = false;
    bool bFailed = false;
};
