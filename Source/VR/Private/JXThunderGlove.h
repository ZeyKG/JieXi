#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"

class AActor;
class ANatureArc;
class UNiagaraComponent;
class UNiagaraSystem;
class UPointLightComponent;
class UProceduralMeshComponent;
class UMaterialInstanceDynamic;
class UStaticMeshComponent;

// This renderer consumes the concert's resolved poses, shot positions and contacts.
// Its clock never participates in judgement, collision, punch readiness or guard timing.
struct FJXThunderGlove
{
    bool Initialize(AActor& Owner);
    void Reset();
    void Suspend();
    void SetHand(int32 Side, const FVector& Wrist, const FVector& Axis, const FVector& FistCenter, double UnitsPerCm=1.);
    void Discharge(int32 Side, const FVector& Fallback, const FVector& Forward);
    void Launch(uint64 Order, int32 Side, const FVector& From);
    void Advance(uint64 Order, const FVector& Point, bool bEnd);
    void ClearFlights();
    void TraceContact(int32 Side, const FVector& Point);
    void Impact(const FTransform& At, double Radius, bool bSmall);
    void Absorb(const FVector& Point);
    void BeginFrame(const FVector& Eye, const FRotator& Look, bool bGuard, const FVector& Centre, float Radius);
    void Render(float Dt);

    bool bReady=false;
    bool bActive=false;

private:
    friend struct FJXMobileFeedback;
    struct FHand
    {
        bool bVisible=false, bSubmitted=false, bFired=false;
        FVector Wrist=FVector::ZeroVector, Axis=FVector::ForwardVector;
        FVector FistCenter=FVector::ZeroVector;
        double UnitsPerCm=1.;
        FVector Tangent=FVector::ZeroVector;
        FVector Origin=FVector::ZeroVector, Aim=FVector::ForwardVector;
        float Age=.065f;
    } Hands[2];
    // Independent T3_1 material time and contact normal for simultaneous punches.
    struct FArc
    {
        TWeakObjectPtr<UProceduralMeshComponent> Mesh;
        TWeakObjectPtr<UMaterialInstanceDynamic> Material;
        TWeakObjectPtr<UNiagaraComponent> Sparks, ContactOverlay;
    };
    struct FTrail
    {
        uint64 Order;
        FVector From, Tip;
        float Released=-1.f;
        float Age=0.f;
        FArc Arc;
        int32 Side;
    };
    struct FImpact
    {
        FVector Centre, Normal;
        double Radius;
        bool bSmall;
        int32 Seed;
        float Age=0.f;
        FArc Arc;
    };
    TArray<FTrail> Trails;
    TArray<FImpact> Bursts;
    TSharedPtr<struct FJXThunderBatch> Arcs;
    TWeakObjectPtr<AActor> Concert;
    TWeakObjectPtr<UNiagaraComponent> FistFX[2];
    TWeakObjectPtr<UStaticMeshComponent> Wrap[2];
    TWeakObjectPtr<UMaterialInstanceDynamic> WrapCurrent[2];
    TStrongObjectPtr<ANatureArc> ArcStyle;
    TStrongObjectPtr<UNiagaraSystem> ContactSystems[4];
    TStrongObjectPtr<UNiagaraSystem> BossContactOverlay;
    TArray<FArc> FreeArcs;
    TWeakObjectPtr<UStaticMeshComponent> Dome;
    TWeakObjectPtr<UMaterialInstanceDynamic> Membrane;
    TWeakObjectPtr<UPointLightComponent> WristLight[2];
    struct FWave
    {
        TWeakObjectPtr<UProceduralMeshComponent> Mesh;
        TWeakObjectPtr<UMaterialInstanceDynamic> Film, Discharge;
        FQuat Rotation=FQuat::Identity;
        float Age=-1.f;
        bool bRaise=false;
    } Waves[3];
    TArray<FVector,TInlineAllocator<3>> PendingContacts;
    FVector BodyCentre=FVector::ZeroVector;
    int32 NextWave=0;
    bool bGuarding=false;
    bool bFramePending=false, bShowGuard=false;
    float ShellRadius=0.f;
    float Time=0.f, GuardTime=0.f, GuardWeight=0.f;
    int32 NextSeed=0;

    void DrawHand(int32 Side);
    FArc TakeArc();
    void RecycleArc(FArc& Arc);
    FVector Knuckles(int32 Side) const;
    void DrawTrail(const FTrail& Trail, const FVector& Outward);
    void DrawImpact(const FImpact& Hit);
    void DrawShield(bool bGuard, float Radius, float Dt);
};
