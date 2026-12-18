#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"

class AActor;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UNiagaraComponent;
class UNiagaraSystem;
class UProceduralMeshComponent;
class USkeletalMeshComponent;
class UVoidShieldComponent;

// FireFist presentation only. The concert supplies hand poses, shot positions and contacts.
struct FJXFireGlove
{
    bool Initialize(AActor& Owner, USkeletalMeshComponent* Left, USkeletalMeshComponent* Right, UVoidShieldComponent* Guard);
    void PresentHand(int32 Side, const FVector& Eye, float Age, float Brace, bool bVisible);
    void Tick(float DeltaSeconds, bool bPaused);
    void Launch(uint64 Order, const FVector& From, const FVector& Velocity);
    void Advance(uint64 Order, const FVector& Position, bool bFinished);
    void Impact(const FVector& Point, float Scale, int32 InstantHand=INDEX_NONE);
    void ClearFlights();
    void Reset();

private:
    friend struct FJXMobileFeedback;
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
    };
    TMap<uint64,FFlight> Flights;
    TArray<FBurst> Bursts;
    TWeakObjectPtr<AActor> Concert;
    TWeakObjectPtr<UVoidShieldComponent> Shield;
    TStrongObjectPtr<UNiagaraSystem> ShotSystem, HitSystem;
    TStrongObjectPtr<UMaterialInterface> Streak;
    float Time=0.f;
};
