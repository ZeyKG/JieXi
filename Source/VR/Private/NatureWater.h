#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "NatureWater.generated.h"

class UMaterialInterface;
class UMaterialInstanceDynamic;
class UNiagaraComponent;
class UNiagaraSystem;
class UPointLightComponent;
class UProceduralMeshComponent;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FWaterSurfaceEvent,const FHitResult&,Hit);

/** Visual effect attached to a hand. Local X aims and local Z lifts the water above the palm. */
UCLASS(Blueprintable)
class VR_API ANatureWater : public AActor
{
    GENERATED_BODY()
public:
    ANatureWater();
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Water|Control") bool bAutoGather=true;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Water|Control",meta=(ClampMin="0",Units="s")) float AutoReleaseAfter=0;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Water|Control") FVector PalmOffset=FVector(0,0,11);
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Water|Control",meta=(ClampMin="0.05",Units="s")) float GatherTime=.53333f;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Water|Control",meta=(ClampMin="1",ClampMax="100",Units="cm")) float WaterRadius=7.35f;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Water|Control",meta=(ClampMin="1")) float TravelSpeed=5500.f;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Water|Contact",meta=(ClampMin="1",Units="cm")) float MaxDistance=4000.f;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Water|Contact") TEnumAsByte<ECollisionChannel> TraceChannel=ECC_Visibility;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Water|Contact") bool bTraceComplex=false;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Water|Contact") bool bShowLanding=true;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Water|Contact",meta=(ClampMin="0",Units="cm")) float LandingRadius=132.f;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Water|Contact",meta=(ClampMin="1",Units="cm")) float SplashRadius=108.f;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Water|Look",meta=(ClampMin="0",ClampMax="2")) float Turbulence=1.f;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Water|Look",meta=(ClampMin="0",ClampMax="2")) float DropletDensity=1.f;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Water|Look",meta=(ClampMin="0",ClampMax="5")) float PulseStrength=1.f;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Water|Look") bool bEnableLight=true;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Water|Look") int32 PatternSeed=1605;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Water|Art") TObjectPtr<UMaterialInterface> LiquidMaterial;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Water|Art") TObjectPtr<UMaterialInterface> FilmMaterial;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Water|Art") TObjectPtr<UNiagaraSystem> SpraySystem;
    UPROPERTY(VisibleAnywhere,BlueprintReadOnly,Category="Water|State") bool bHolding=false;
    UPROPERTY(VisibleAnywhere,BlueprintReadOnly,Category="Water|State") bool bTravelling=false;
    UPROPERTY(VisibleAnywhere,BlueprintReadOnly,Category="Water|State") bool bSplashing=false;
    UPROPERTY(VisibleAnywhere,BlueprintReadOnly,Category="Water|State") FVector WaterCenter=FVector::ZeroVector;
    UPROPERTY(VisibleAnywhere,BlueprintReadOnly,Category="Water|State") FHitResult Landing;
    UPROPERTY(VisibleAnywhere,BlueprintReadOnly,Category="Water|State") FHitResult LastContact;
    UPROPERTY(BlueprintAssignable,Category="Water|Contact") FWaterSurfaceEvent OnSplash;
    UFUNCTION(BlueprintCallable,Category="Water") void GatherWater();
    UFUNCTION(BlueprintCallable,Category="Water") void ReleaseWater();
    UFUNCTION(BlueprintCallable,Category="Water") void ClearWater();
    UFUNCTION(BlueprintCallable,Category="Water") void AimAt(FVector WorldPoint);
    UFUNCTION(BlueprintCallable,Category="Water") void AimForward();
    /** Offline review steps. Normal gameplay uses Tick. */
    UFUNCTION(BlueprintCallable,Category="Water") void AdvanceWater(float Seconds);
    // Concert owns the clock and the projectile. This instance only gathers above the hand.
    bool PrepareHeldOrb(int32 Hand);
    void PresentHeldOrb(bool bShow,const FVector& Center,float Radius,float DeltaSeconds,float RefillSeconds);
    // External flight uses the concert's swept position and never performs a second trace.
    bool BeginDrivenFlight(const FVector& From,const FVector& Direction);
    void AdvanceDrivenFlight(const FVector& Position,float Age);
    void EndDrivenFlight();
    void SplashAt(const FVector& Point,const FVector& Normal,float RadiusCm);
    void PresentDrivenWater(float DeltaSeconds,bool bPaused);
    bool IsWaterIdle() const { return !bHolding && !bTravelling && !bSplashing && !bPendingDraw && TravelAge>=.4f; }
protected:
    virtual void BeginPlay() override;
private:
    UPROPERTY(VisibleAnywhere,Category="Water|Components") TObjectPtr<UProceduralMeshComponent> Body;
    UPROPERTY(VisibleAnywhere,Category="Water|Components") TObjectPtr<UProceduralMeshComponent> Films;
    UPROPERTY(VisibleAnywhere,Category="Water|Components") TObjectPtr<UPointLightComponent> Glint;
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Liquid;
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Thin;
    UPROPERTY(Transient) TObjectPtr<UNiagaraComponent> Spray;
    FVector Aim=FVector::ZeroVector, Launch=FVector::ZeroVector, Course=FVector::ForwardVector;
    FVector LocalHit=FVector::ZeroVector, LocalAxis=FVector::UpVector;
    float Time=0,Hold=0,TravelAge=100,ImpactAge=100,Range=0;
    bool bPoint=false;
    bool bPendingDraw=false;
    bool bDriven=false;
    bool bHasGathered=false;
    TSharedPtr<struct FWaterSurfaceBuffers> Surfaces;
    bool PrepareMaterials();
    FVector Heading() const;
    bool FindSurface(FHitResult& Out,FVector From,FVector To,float Radius) const;
    void Touch(const FHitResult& Hit);
    void DrawWater();
    void DropSpray();
};

