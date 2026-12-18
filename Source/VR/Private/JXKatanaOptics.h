#pragma once

#include "CoreMinimal.h"

class AActor;
class UMaterialInstanceDynamic;
class UPostProcessComponent;
class UProceduralMeshComponent;
class USkeletalMeshComponent;
struct FJXPulseWard;

namespace JXKatana
{
class FOptics : public TSharedFromThis<FOptics>
{
public:
    ~FOptics();
    bool Start(AActor& Owner, USkeletalMeshComponent& Body);
    void Update(double SongTime, UProceduralMeshComponent* First, UProceduralMeshComponent* Second);
    void SetWard(const FJXPulseWard& Ward);

private:
    void Stop();
    void OnPose();
    void ApplyHand();
    struct FSample
    {
        double Time;
        FVector Tip, Base;
    };
    struct FHistory
    {
        TArray<FSample, TInlineAllocator<16>> Samples;
        uint64 Frame = MAX_uint64;
        FSample Record(const FSample& Now, double Delay);
    };
    struct FField
    {
        FHistory History;
        double Time = -1., Gain = 0., Radius = 0.;
        bool Apply(UMaterialInstanceDynamic& MID, FName Name, double Now) const;
    };
    struct FWave : FField
    {
        TWeakObjectPtr<UProceduralMeshComponent> Mesh;
    };
    FField Hand;
    FWave Waves[2];
    TWeakObjectPtr<USkeletalMeshComponent> Samurai;
    TWeakObjectPtr<UPostProcessComponent> Lens;
    TWeakObjectPtr<UMaterialInstanceDynamic> Hiss;
    FDelegateHandle PoseHandle;
    uint64 UpdateFrame = MAX_uint64;
    double Clock = 0.;
    bool bHand = false, bWave = false, bWard = false;
    bool bLoggedHand = false, bLoggedWave = false, bLoggedWard = false;
};
}
