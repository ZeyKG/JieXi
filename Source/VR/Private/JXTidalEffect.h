#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "JXTidalEffect.generated.h"

class UJXFractureRoom;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UPointLightComponent;
class UProceduralMeshComponent;
class UStaticMesh;
class UStaticMeshComponent;

/**
 * T4.1 / T4.2 presentation. The concert owns both clocks and all collision.
 * A glove uses local +Z for the forearm. A cast lives in world space after release.
 */
UCLASS(Blueprintable)
class VR_API AJXTidalEffect : public AActor
{
    GENERATED_BODY()
public:
    AJXTidalEffect();

    UPROPERTY(EditDefaultsOnly,Category="Tide|Art") TObjectPtr<UMaterialInterface> CurrentMaterial;
    UPROPERTY(EditDefaultsOnly,Category="Tide|Art") TObjectPtr<UMaterialInterface> SprayMaterial;
    UPROPERTY(EditDefaultsOnly,Category="Tide|Art") TObjectPtr<UMaterialInterface> BreakerMaterial;
    UPROPERTY(EditDefaultsOnly,Category="Tide|Art") TObjectPtr<UMaterialInterface> IronMaterial;
    UPROPERTY(EditDefaultsOnly,Category="Tide|Art") TObjectPtr<UStaticMesh> AnchorModel;
    UPROPERTY(EditAnywhere,Category="Tide|Look",meta=(ClampMin="0",ClampMax="3")) float FoamStrength=1.f;
    UPROPERTY(EditAnywhere,Category="Tide|Look",meta=(ClampMin="0",ClampMax="3")) float SplashStrength=1.f;
    UPROPERTY(EditAnywhere,Category="Tide|Look",meta=(ClampMin="0.5",ClampMax="2")) float AnchorScale=1.f;
    /** First appearance only. Punch resets always use the concert's fast refill. */
    UPROPERTY(EditAnywhere,Category="Tide|Look",meta=(ClampMin=".1",ClampMax="2",Units="s")) float InitialGatherSeconds=22.f/30.f;

    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Category="Tide|State") bool bGlove=false;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Category="Tide|State") bool bTravelling=false;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Category="Tide|State") bool bSplashing=false;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Category="Tide|State") float TimeHeld=0.f;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Category="Tide|State") float ChargeFraction=0.f;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Category="Tide|State") FVector WaterCenter=FVector::ZeroVector;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Category="Tide|State") float TravelAge=0.f;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Category="Tide|State") float ImpactAge=0.f;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Category="Tide|State") float AnchorHeight=0.f;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Category="Tide|State") int32 HandIndex=0;

    UFUNCTION(BlueprintCallable,Category="Tide|Charge") bool ConfigureForGlove(int32 Hand,float GatherSeconds);
    UFUNCTION(BlueprintCallable,Category="Tide|Charge") void RewindCharge();
    UFUNCTION(BlueprintCallable,Category="Tide|Charge") void AdvanceCharge(float Seconds);
    UFUNCTION(BlueprintCallable,Category="Tide|Cast") bool BeginCast(FVector From,FVector Direction,FVector Palm,int32 Hand);
    UFUNCTION(BlueprintCallable,Category="Tide|Cast") void AdvanceDrivenFlight(FVector Position,float Age);
    UFUNCTION(BlueprintCallable,Category="Tide|Cast") void EndDrivenFlight();
    UFUNCTION(BlueprintCallable,Category="Tide|Cast") void SplashAt(FVector Point,FVector Normal,float HeightCm,bool bOnTarget=false);
    UFUNCTION(BlueprintCallable,Category="Tide|Cast") void PresentCast(float DeltaSeconds,bool bPaused);
    UFUNCTION(BlueprintCallable,Category="Tide|Cast") void ClearWater();
    bool IsWaterIdle() const { return !bGlove && !bTravelling && !bSplashing && !bTail; }
    bool HasGloveArt() const { return CurrentMaterial && SprayMaterial; }
    bool HasArt() const;
    void FitToOpening(const UJXFractureRoom& Room,FVector Eye);
    void ResolveOverlap(TConstArrayView<TWeakObjectPtr<AJXTidalEffect>> Pool,int32 Index);
private:
    UPROPERTY(VisibleAnywhere,Category="Tide") TObjectPtr<UProceduralMeshComponent> Currents;
    UPROPERTY(VisibleAnywhere,Category="Tide") TObjectPtr<UProceduralMeshComponent> Spray;
    UPROPERTY(VisibleAnywhere,Category="Tide") TObjectPtr<UProceduralMeshComponent> Breakers;
    UPROPERTY(VisibleAnywhere,Category="Tide") TObjectPtr<UStaticMeshComponent> Anchor;
    UPROPERTY(VisibleAnywhere,Category="Tide") TObjectPtr<UPointLightComponent> Bounce;
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> WaterMID;
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> SprayMID;
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> BreakerMID;
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> IronMID;

    TSharedPtr<struct FJXTideMeshes> Meshes;
    FVector Origin=FVector::ZeroVector;
    FVector Course=FVector::ForwardVector;
    FVector Lip=FVector::ZeroVector;
    FVector SurfaceNormal=FVector::UpVector;
    float GatherTime=.22f;
    float ReleaseAge=0.f;
    int32 Cycle=0;
    float ExposureWeight=1.f;
    float MetalRetreat=0.f;
    float TargetOffset=0.f;
    bool bTarget=false;
    bool bTail=false;
    bool bPendingDraw=false;
    bool Prepare(bool bHand);
    void DrawCast();
    void Reflect(const FVector& At,float Radius,float Strength,bool bWarm=false);
};
