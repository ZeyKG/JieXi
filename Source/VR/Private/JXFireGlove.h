#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"

class AActor;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UNiagaraComponent;
class UNiagaraSystem;
class UProceduralMeshComponent;
class UPostProcessComponent;
class USkeletalMeshComponent;
class UVoidShieldComponent;

// FireFist presentation only. The concert supplies hand poses, shot positions and contacts.
struct FJXFireGlove
{
    // Local +Y points along the middle finger and -Z is the outward palm normal.
    static FVector PalmOffset() { return FVector(0.,5.6,-4.); }
    bool Initialize(AActor& Owner, USkeletalMeshComponent* Left, USkeletalMeshComponent* Right, UVoidShieldComponent* Guard,
        UMaterialInterface* ImpactLens);
    void PresentHand(int32 Side, const FVector& Eye, float Age, float Brace, bool bVisible);
    void Tick(float DeltaSeconds, bool bPaused);
    void Launch(uint64 Order, const FVector& From, const FVector& Velocity);
    void Advance(uint64 Order, const FVector& Position, bool bFinished);
    void Impact(const FVector& Point, float Scale, int32 InstantHand);
    void ImpactFlight(const FVector& Point, float Distance, bool bBoss, bool bBlocked);
    void ClearFlights();
    void Reset();

private:
    friend struct FJXMobileFeedback;
#if WITH_EDITOR
    friend struct FJXWallEditorRegression;
    friend struct FJXCityHandPhaseRegression;
#endif
    struct FHand
    {
        TWeakObjectPtr<USkeletalMeshComponent> Mesh;
        TWeakObjectPtr<UProceduralMeshComponent> Flame;
        TWeakObjectPtr<UNiagaraComponent> Smoke;
    } Hands[2];
    struct FFlight
    {
        FVector Origin;
        FVector Direction;
        double Speed=0.;
        double Distance=0.;
        TWeakObjectPtr<UNiagaraComponent> Meteor;
        TWeakObjectPtr<UProceduralMeshComponent> Lines;
    };
    struct FBurst
    {
        TWeakObjectPtr<UNiagaraComponent> Sparks;
        TWeakObjectPtr<UProceduralMeshComponent> Trace;
        float Age=0.f;
        uint64 SpawnFrame=0;
        float InitialScale=0.f;
        float ParticleScale=0.f;
        FVector Contact=FVector::ZeroVector;
        float HeatRadius=0.f;
    };
    // Keep the same footprint as before. Only the refraction amplitude changes.
    static constexpr float BossHeatGain=1.45f;
    void SpawnImpact(const FVector& Point, float Scale, int32 InstantHand, float HeatRadius);
#if PLATFORM_WINDOWS
    TWeakObjectPtr<UPostProcessComponent> HeatVolume;
    TWeakObjectPtr<UMaterialInstanceDynamic> HeatMaterial;
    void UpdateHeat(bool bPaused);
#endif
    TMap<uint64,FFlight> Flights;
    TArray<FBurst> Bursts;
    TWeakObjectPtr<AActor> Concert;
    TWeakObjectPtr<UVoidShieldComponent> Shield;
    TStrongObjectPtr<UNiagaraSystem> ShotSystem, HitSystem, EnemySystem;
    TStrongObjectPtr<UMaterialInterface> Streak;
    float Time=0.f;
};
