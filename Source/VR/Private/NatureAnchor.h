#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "NatureAnchor.generated.h"

class UProceduralMeshComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UNiagaraSystem;
class UNiagaraComponent;
class UPointLightComponent;

/** T4.1 | Origin between the palms, local +X away from the user, +Z up. */
UCLASS(Blueprintable)
class VR_API ANatureAnchor : public AActor
{
    GENERATED_BODY()
public:
    ANatureAnchor();
    virtual void Tick(float Dt) override;
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    UFUNCTION(BlueprintCallable,Category="Anchor") void StartCharge();
    UFUNCTION(BlueprintCallable,Category="Anchor") void StopCharge();
    UFUNCTION(BlueprintCallable,Category="Anchor") void AdvanceCharge(float Seconds);
    /** Reuse the same materials and spray pool for the next manually driven charge. */
    void RewindCharge();
    void ConfigureForGlove(float GatherSeconds);
    void SetChargeHidden(bool bHide);
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Anchor|Timing") bool bAutoCharge=true;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Anchor|Timing",meta=(ClampMin="0.1",Units="s")) float GatherTime=.7f;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Anchor|Timing",meta=(ClampMin=".25",ClampMax="3")) float FlowSpeed=1.f;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Anchor|Flow",meta=(ClampMin="7",ClampMax="40",Units="cm")) float OrbitRadius=20.8f;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Anchor|Flow",meta=(ClampMin="0",ClampMax="3")) float CurrentStrength=1.f;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Anchor|Flow",meta=(ClampMin="0",ClampMax="3")) float FoamStrength=1.f;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Anchor|Optics",meta=(ClampMin="0",ClampMax="3")) float Dispersion=1.f;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Anchor|Optics",meta=(ClampMin="0",ClampMax="3")) float GlyphStrength=1.f;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Anchor|Optics",meta=(ClampMin="0",ClampMax="3")) float CoreIntensity=1.f;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Anchor|Optics") bool bPalmLight=true;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Anchor|Art") TObjectPtr<UMaterialInterface> CurrentMaterial;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Anchor|Art") TObjectPtr<UMaterialInterface> LightMaterial;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Anchor|Art") TObjectPtr<UNiagaraSystem> SpraySystem;
    UPROPERTY(VisibleAnywhere,BlueprintReadOnly,Category="Anchor|State") bool bCharging=false;
    UPROPERTY(VisibleAnywhere,BlueprintReadOnly,Category="Anchor|State") float ChargeFraction=0.f;
    UPROPERTY(VisibleAnywhere,BlueprintReadOnly,Category="Anchor|State") float TimeHeld=0.f;
private:
    UPROPERTY(VisibleAnywhere,Category="Anchor|Components") TObjectPtr<UProceduralMeshComponent> Currents;
    UPROPERTY(VisibleAnywhere,Category="Anchor|Components") TObjectPtr<UProceduralMeshComponent> Radiance;
    UPROPERTY(VisibleAnywhere,Category="Anchor|Components") TObjectPtr<UPointLightComponent> Bounce;
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Water;
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Shine;
    UPROPERTY(Transient) TArray<TObjectPtr<UNiagaraComponent>> Pool;
    TArray<float> Ages;
    float SprayWait=0.f;
    double Clock=0.;
    int32 NextSlot=0;
    bool bGlove=false;
    TSharedPtr<struct FAnchorSurfaces> Surfaces;
    void Spray(float Dt);
    void Draw();
};
