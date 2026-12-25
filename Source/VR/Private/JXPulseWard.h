#pragma once

#include "CoreMinimal.h"

class AActor;
class UStaticMeshComponent;
class USkeletalMeshComponent;
class UMaterialInstanceDynamic;
namespace JXKatana { class FOptics; }

// A single analytical sphere serves both the outgoing-shot sweep and the film.
// All dimensions are world centimetres. Impact directions travel with the boss.
struct FJXPulseWard
{
    static constexpr double Duration=.82;
    struct FHit
    {
        FVector Normal=FVector::ZeroVector;
        double Age=Duration;
        FVector Local=FVector::ZeroVector;
        double Start=-1.;
    };
    FHit Hits[3];
    FVector Center=FVector::ZeroVector;
    FVector LastImpactNormal=FVector::ZeroVector;
    double Radius=0.;
    int32 ImpactCount=0;
    TWeakObjectPtr<UStaticMeshComponent> Shell;

    ~FJXPulseWard();
    bool Start(AActor& Owner, USkeletalMeshComponent& Body);
    void Update(double Now, FVector Crown, JXKatana::FOptics* Optics);
    bool Sweep(FVector From, FVector To, double BallRadius, double& Fraction, FVector& Point) const;
    void Impact(FVector Point, JXKatana::FOptics* Optics);

private:
    TWeakObjectPtr<USkeletalMeshComponent> Samurai;
    TWeakObjectPtr<UMaterialInstanceDynamic> Film;
    FQuat Rotation=FQuat::Identity;
    TArray<int32> Extremities;
    double Clock=-1., BaseRadius=0., MeshRadius=1.;
    void Present(JXKatana::FOptics* Optics);
};
