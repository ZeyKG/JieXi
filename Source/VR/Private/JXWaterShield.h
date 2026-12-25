#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "JXWaterShield.generated.h"

class UMaterialInterface;
class UMaterialInstanceDynamic;
class UProceduralMeshComponent;

/** A real, two-sided water film. The concert still owns timing and defense. */
UCLASS(Blueprintable)
class VR_API AJXWaterShield : public AActor
{
    GENERATED_BODY()
public:
    AJXWaterShield();

    UPROPERTY(EditDefaultsOnly,Category="Water|Guard") TObjectPtr<UMaterialInterface> ShellMaterial;
    UPROPERTY(EditDefaultsOnly,Category="Water|Guard") TObjectPtr<UMaterialInterface> RippleMaterial;
    UPROPERTY(EditAnywhere,Category="Water|Guard",meta=(ClampMin="0",ClampMax="3")) float FilmStrength=1.f;
    UPROPERTY(EditAnywhere,Category="Water|Guard",meta=(ClampMin="0",ClampMax="3")) float RingStrength=1.f;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Category="Water|Guard") bool bRaised=false;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Category="Water|Guard") float Lift=0.f;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Category="Water|Guard") float FilmTime=0.f;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Category="Water|Guard") int32 RippleCount=0;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Category="Water|Guard") FVector LastContact=FVector::ZeroVector;
    static constexpr float GameplayRadius=140.f;
    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Category="Water|Guard") float SphereRadius=GameplayRadius;

    UFUNCTION(BlueprintCallable,Category="Water|Guard") bool PrepareShield(float Radius,float BelowEye);
    UFUNCTION(BlueprintCallable,Category="Water|Guard") void PresentShield(FVector Eye,FRotator Look,bool bGuarding,float DeltaSeconds,bool bPaused=false);
    UFUNCTION(BlueprintCallable,Category="Water|Guard") bool Absorb(FVector Point);
    UFUNCTION(BlueprintCallable,Category="Water|Guard") void ClearShield();
    bool HasPresentation() const;
    bool IsGuarding() const { return bRaised; }
    bool IsRaisedWithoutCollision() const;
    FVector SurfacePoint(FVector2D UV) const;
    bool Intercept(const FVector& Eye,const FVector& Origin,const FVector& Target,double ProjectileRadius,
        FVector& Stop,FVector& Contact) const;
    FVector Facing() const { return LookRotation.GetForwardVector(); }
    // Scale premultiplied light and opacity together on both the mesh and the XR film.
    float GetFilmLight() const { return FilmStrength*.38f; }

private:
    UPROPERTY(VisibleAnywhere,Category="Water|Guard") TObjectPtr<UProceduralMeshComponent> Surface;
    UPROPERTY(VisibleAnywhere,Category="Water|Guard") TObjectPtr<UProceduralMeshComponent> Ripples;
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> ShellMID;
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> RippleMID;
    TSharedPtr<struct FJXWaterGuardMesh> Mesh;
    FQuat LookRotation=FQuat::Identity;
    float Drop=GameplayRadius/3.f;
    bool bPlaced=false;
    void Place(FVector Eye,FRotator Look);
    void UpdateRipples();
};
