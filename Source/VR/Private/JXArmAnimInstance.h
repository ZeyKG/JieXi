#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "JXArmAnimInstance.generated.h"

// The mesh origin is the wrist. Only value types cross to the animation worker.
struct FJXArmPose
{
    FQuat Forearm = FQuat::Identity;
    FQuat Upper = FQuat::Identity;
    double Grip = 0.;
    double Pinch = 0.;
    double Point = 0.;
};

UCLASS(Transient)
class UJXArmAnimInstance final : public UAnimInstance
{
    GENERATED_BODY()
public:
    FJXArmPose Target;
    double ReadingHeight = 0.;
    double RecoveryArc = 0.; // Game thread only, retained across interrupted strikes.

protected:
    virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override;
    virtual void DestroyAnimInstanceProxy(FAnimInstanceProxy* InProxy) override;
};
