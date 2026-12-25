#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "NatureArc.generated.h"

class UMaterialInterface;
class UNiagaraSystem;
class UNiagaraComponent;
class UPointLightComponent;
class UProceduralMeshComponent;
namespace NatureArc { struct FMesh; }

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FNatureArcContact, const FHitResult&, Hit);

/** Cosmetic continuous discharge. Attach the origin to a hand socket, local +X aims the ray. */
UCLASS(Blueprintable)
class VR_API ANatureArc : public AActor
{
    GENERATED_BODY()
public:
    ANatureArc();
    virtual void Tick(float DeltaSeconds) override;
    virtual void OnConstruction(const FTransform& Transform) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Arc|Control") bool bAutoStart=true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Arc|Control", meta=(ClampMin="0",Units="s")) float ChargeTime=1.40f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Arc|Control", meta=(ClampMin="1",Units="cm")) float MaxDistance=2400.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Arc|Contact") TEnumAsByte<ECollisionChannel> TraceChannel=ECC_Visibility;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Arc|Contact") bool bTraceComplex=false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Arc|Contact", meta=(ClampMin="5",ClampMax="600",Units="cm")) float SurfaceReach=215.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Arc|Contact", meta=(ClampMin="0",ClampMax="9")) int32 SurfaceBranches=5;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Arc|Contact", meta=(ClampMin="0",ClampMax="4",Units="s")) float MarkLifetime=.74f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Arc|Contact") bool bContactLight=true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Arc|Contact",meta=(ClampMin="0")) float LightPower=6.5f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Arc|Shape",meta=(ClampMin="0.05",ClampMax="5")) float FilamentWidth=1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Arc|Shape",meta=(ClampMin="2",ClampMax="40")) float FlashRate=14.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Arc|Shape") int32 PatternSeed=37148;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Arc|Atmosphere",meta=(ClampMin="0",ClampMax="3")) float SmokeDensity=1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Arc|Atmosphere",meta=(ClampMin="0.25",ClampMax="2")) float SmokeSpread=1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Arc|Atmosphere",meta=(ClampMin="0",ClampMax="2")) float FlashStrength=1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Arc|Art") TObjectPtr<UMaterialInterface> FilamentMaterial;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Arc|Art") TObjectPtr<UMaterialInterface> ResidueMaterial;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Arc|Art") TObjectPtr<UNiagaraSystem> ContactEffect;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Arc|Art",meta=(ClampMin=".04",Units="s")) float SparkInterval=.09f;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Arc|State") bool bEnergized=false;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Arc|State") bool bHasContact=false;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Arc|State") FHitResult Contact;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Arc|State") int32 SurfaceTurnCount=0;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Arc|State") int32 SurfacePointCount=0;
    /** A secondary, measured connection from a wall to a lower surface. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Arc|State") bool bGroundReturn=false;
    /** Fires on initial contact or on changing the component being touched. No damage is applied. */
    UPROPERTY(BlueprintAssignable, Category="Arc|Contact") FNatureArcContact OnSurfaceEntered;
    UPROPERTY(BlueprintAssignable, Category="Arc|Contact") FNatureArcContact OnSurfaceLeft;

    UFUNCTION(BlueprintCallable, Category="Arc") void StartArc(bool bSkipCharge=false);
    UFUNCTION(BlueprintCallable, Category="Arc") void StopArc();
    /** Direction from origin to this world point. The first blocking surface determines reach. */
    UFUNCTION(BlueprintCallable, Category="Arc") void SetAimPoint(FVector WorldPoint);
    UFUNCTION(BlueprintCallable, Category="Arc") void UseForwardAim();
    /** Manual advance for offline preview. During play normal actor ticking drives the same routine. */
    UFUNCTION(BlueprintCallable, Category="Arc") void AdvanceArc(float DeltaSeconds);
protected:
    virtual void BeginPlay() override;
private:
    UPROPERTY(VisibleAnywhere, Category="Arc|Components") TObjectPtr<UProceduralMeshComponent> Channels;
    UPROPERTY(VisibleAnywhere, Category="Arc|Components") TObjectPtr<UProceduralMeshComponent> Marks;
    UPROPERTY(VisibleAnywhere, Category="Arc|Components") TObjectPtr<UPointLightComponent> Bounce;
    UPROPERTY(VisibleAnywhere, Category="Arc|Components") TObjectPtr<UPointLightComponent> SourceGlow;
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> ActiveMaterial;
    UPROPERTY(Transient) TArray<TObjectPtr<UNiagaraComponent>> SparkPool;
    struct FStamp
    {
        TWeakObjectPtr<UPrimitiveComponent> Component;
        FVector LocalPoint, LocalU, LocalV;
        float Age=0.f;
        float Seed=0.f;
    };
    TArray<FStamp> Stamps;
    // World positions are captured at emission. A previous discharge cannot
    // jump to a new surface when the trace is interrupted.
    struct FPlume
    {
        FVector Origin, Velocity, Roll;
        float Age, Life, Radius, Energy, Phase;
        float LocalLight=1.f;
        bool bHand=false, bStream=false;
    };
    TArray<FPlume> Plumes;
    FRandomStream AirStream;
    float HandTimer=0.f, ImpactTimer=0.f, PulseTime=0.f, PulseWait=0.f;
    float PulseSize=0.f, Flash=0.f, Dispersal=0.f, HandFlash=0.f;
    FVector PreviousHand=FVector::ZeroVector;
    bool bShedVapour=false;
    void UpdateAir(float Dt, float Charge, bool Changed);
    void DrawAir(NatureArc::FMesh& Mesh) const;
    TArray<float> SparkAges;
    bool bUsePoint=false;
    FVector AimPoint=FVector::ZeroVector;
    float Elapsed=0.f, SparkTimer=0.f;
    int32 NextSpark=0;
    void RenderDischarge(const FVector& Start, const FVector& Direction, float Charge);
    void AdvanceFX(float Dt);
    void TraceResidue(float Dt);
    void NewSpark(const FHitResult& Hit);
    bool Probe(FHitResult& Out, const FVector& Start, const FVector& End) const;
    void ReleaseSparks();
};

