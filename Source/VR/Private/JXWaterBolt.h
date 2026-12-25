#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "JXWaterBolt.generated.h"

class UMaterialInterface;
class UMaterialInstanceDynamic;
class UPointLightComponent;
class UProceduralMeshComponent;

/** T5.1 surface spray with a pressure front only on confirmed enemy hits.
 *  A separate T5.1 orb stays with the hand until release. */
UCLASS(Blueprintable)
class VR_API AJXWaterBolt : public AActor
{
    GENERATED_BODY()
public:
    AJXWaterBolt();

    UPROPERTY(EditDefaultsOnly,Category="Water|Art") TObjectPtr<UMaterialInterface> FilmMaterial;
    UPROPERTY(EditDefaultsOnly,Category="Water|Art") TObjectPtr<UMaterialInterface> SprayMaterial;
    UPROPERTY(EditDefaultsOnly,Category="Water|Art") TObjectPtr<UMaterialInterface> SplashMaterial;
    UPROPERTY(EditDefaultsOnly,Category="Water|Art") TObjectPtr<UMaterialInterface> PressureMaterial;
    UPROPERTY(EditAnywhere,Category="Water|Look",meta=(ClampMin="0",ClampMax="3")) float PressureStrength=1.f;
    UPROPERTY(EditAnywhere,Category="Water|Look",meta=(ClampMin=".3",ClampMax="2")) float PressureScale=1.f;
    UPROPERTY(EditAnywhere,Category="Water|Look",meta=(ClampMin="2",ClampMax="15",Units="cm")) float OrbRadius=7.35f;
    UPROPERTY(EditAnywhere,Category="Water|Look",meta=(ClampMin=".25",ClampMax="2")) float RingScale=1.f;
    UPROPERTY(EditAnywhere,Category="Water|Look",meta=(ClampMin=".25",ClampMax="2")) float SplashScale=1.f;
    UPROPERTY(EditAnywhere,Category="Water|Look",meta=(ClampMin="0",ClampMax="3")) float FilmStrength=1.f;
    UPROPERTY(EditAnywhere,Category="Water|Look",meta=(ClampMin="0",ClampMax="3")) float SprayStrength=1.f;
    UPROPERTY(EditAnywhere,Category="Water|Look",meta=(ClampMin="0",ClampMax="3")) float SplashStrength=1.f;

    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Category="Water|State") bool bTravelling=false;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Category="Water|State") bool bSplashing=false;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Category="Water|State") bool bBossWave=false;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Category="Water|State") bool bTail=false;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Category="Water|State") int32 HandIndex=0;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Category="Water|State") FVector WaterCenter=FVector::ZeroVector;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Category="Water|State") FVector SurfaceNormal=FVector::UpVector;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Category="Water|State") float TravelAge=0.f;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Category="Water|State") float ImpactAge=0.f;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Category="Water|State") float SplashRadius=0.f;

    UFUNCTION(BlueprintCallable,Category="Water|Flight") bool BeginCast(FVector From,FVector Direction,FVector Palm,int32 Hand);
    UFUNCTION(BlueprintCallable,Category="Water|Flight") void AdvanceDrivenFlight(FVector Position,float Age);
    UFUNCTION(BlueprintCallable,Category="Water|Flight") void EndDrivenFlight();
    UFUNCTION(BlueprintCallable,Category="Water|Flight") void SplashAt(FVector Point,FVector Normal,float RadiusCm,bool bOnTarget=false);
    void SplashAtSmallEnemy(FVector Point,FVector Normal,float RadiusCm);
    float SplashWeight() const;
    // Legacy Blueprint entry point. Only a confirmed enemy splash can start a wave.
    UFUNCTION(BlueprintCallable,Category="Water|Flight") bool AccentuateBossHit();
    UFUNCTION(BlueprintCallable,Category="Water|Flight") void PresentCast(float DeltaSeconds,bool bPaused);
    UFUNCTION(BlueprintCallable,Category="Water|Flight") void ClearWater();
    UFUNCTION(BlueprintPure,Category="Water|Flight") bool IsWaterIdle() const { return !bTravelling && !bSplashing && !bTail && !bPendingDraw; }
    bool HasArt() const;
    bool PrepareDrawing();
    void ResolveOverlap(TConstArrayView<TWeakObjectPtr<AJXWaterBolt>> Pool);

private:
    UPROPERTY(VisibleAnywhere,Category="Water") TObjectPtr<UProceduralMeshComponent> Film;
    UPROPERTY(VisibleAnywhere,Category="Water") TObjectPtr<UProceduralMeshComponent> Spray;
    UPROPERTY(VisibleAnywhere,Category="Water") TObjectPtr<UProceduralMeshComponent> Splash;
    UPROPERTY(VisibleAnywhere,Category="Water") TObjectPtr<UProceduralMeshComponent> BossPressure;
    UPROPERTY(VisibleAnywhere,Category="Water") TObjectPtr<UPointLightComponent> Bounce;
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> FilmMID;
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> SprayMID;
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> SplashMID;
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> PressureMID;
    TSharedPtr<struct FJXWaterBoltMeshes> Meshes;

    FVector Origin=FVector::ZeroVector;
    FVector Course=FVector::ForwardVector;
    FVector PalmOffset=FVector::ZeroVector;
    bool bTarget=false;
    bool bSmallEnemy=false;
    bool bPendingDraw=false;
    float ExposureWeight=1.f;
    int32 ReleaseNumber=0;
    void Draw();
    void Illuminate(FVector At,float Range,float Strength);
};
