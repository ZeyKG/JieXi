#pragma once

#include "Animation/AnimInstance.h"
#include "CoreMinimal.h"
#include "JXCityMageAnimInstance.generated.h"

class UAnimSequence;

struct FJXCityMagePoseSample
{
    UAnimSequence* Clip = nullptr;
    double Seconds = 0.;
    float Weight = 1.f;
    int32 Motion = 0;
};

// One target per hand, in skeletal mesh component space. The car and the
// animation share the same clock: mark, lift, draw, release, recovery.
struct FJXCityMageThrowPose
{
    FVector CarCS = FVector::ZeroVector;
    FVector PlayerCS = FVector::ZeroVector;
    double Phase = 0.; // 0..1 mark, 1..2 lift, 2..3 draw, 3..4 push, 4..5 recover
    float Weight = 0.f;
    bool bLeft = false;
};

UCLASS(Transient)
class UJXCityMageAnimInstance final : public UAnimInstance
{
    GENERATED_BODY()

public:
    void SetPoseFrame(TConstArrayView<FJXCityMagePoseSample> Target, double ElapsedSeconds, bool bHitPriority = false);
    void SetThrowPose(const FJXCityMageThrowPose& Pose);

protected:
    virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override;
    virtual void DestroyAnimInstanceProxy(FAnimInstanceProxy* InProxy) override;

private:
    friend struct FJXCityMageAnimProxy;
    friend struct FJXWallEditorRegression;
    // The owning concert retains the clips for the lifetime of this instance.
    TArray<FJXCityMagePoseSample, TInlineAllocator<8>> BlendedPoses;
    FJXCityMageThrowPose ThrowPoses[2];
    float ThrowFadeStep = 1.f;
};
