#include "JXArmAnimInstance.h"
#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimNodeBase.h"
#include "BoneContainer.h"
#include "ReferenceSkeleton.h"

namespace
{
FQuat Bend(double Degrees)
{
    return FQuat(FVector::ForwardVector, FMath::DegreesToRadians(-Degrees));
}

struct FArmProxy final : FAnimInstanceProxy
{
    explicit FArmProxy(UAnimInstance* Instance) : FAnimInstanceProxy(Instance) {}
    FJXArmPose Target;

    void PreUpdate(UAnimInstance* Instance, float Dt) override
    {
        FAnimInstanceProxy::PreUpdate(Instance, Dt);
        Target = CastChecked<UJXArmAnimInstance>(Instance)->Target;
    }

    bool Evaluate(FPoseContext& Output) override
    {
        Output.ResetToRefPose();
        const FBoneContainer& Bones = Output.Pose.GetBoneContainer();
        auto Rotate = [&](FName Name, const FQuat& Delta)
        {
            const int32 Index = Bones.GetReferenceSkeleton().FindBoneIndex(Name);
            if (Index == INDEX_NONE) return;
            const auto Bone = Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Index));
            if (Bone.IsValid())
            {
                auto& T = Output.Pose[Bone];
                T.SetRotation((Delta * T.GetRotation()).GetNormalized());
            }
        };
        Rotate(TEXT("lowerarm_r"), Target.Forearm);
        Rotate(TEXT("upperarm_r"), Target.Forearm.Inverse() * Target.Upper);

        // All phalanges share the wrist's bind axes. Bring the fingers together
        // before curling, with the little finger leading and the thumb outside.
        static const FName Digits[][3] = {
            {TEXT("index_01_r"), TEXT("index_02_r"), TEXT("index_03_r")},
            {TEXT("middle_01_r"), TEXT("middle_02_r"), TEXT("middle_03_r")},
            {TEXT("ring_01_r"), TEXT("ring_02_r"), TEXT("ring_03_r")},
            {TEXT("pinky_01_r"), TEXT("pinky_02_r"), TEXT("pinky_03_r")}
        };
        constexpr double Gather[] = {3.8, .4, -6., -10.};
        constexpr double Cup[] = {4., 1., -2., -6.};
        for (int32 I = 0; I < 4; ++I)
        {
            const double Curl = FMath::Clamp(Target.Grip + .032 * I * (1. - Target.Grip), 0., 1.);
            const double Flex = FMath::Lerp(Curl, I == 0 ? .4 : .71, Target.Pinch);
            const double T = FMath::Lerp(Flex, I == 0 ? 0. : .63 + .06*I, Target.Point);
            const FQuat Align(FVector::UpVector, FMath::DegreesToRadians(Gather[I] * (.4 + .6*T) * (I==0 ? 1.-Target.Point : 1.)));
            const FQuat Inward(FVector::RightVector, FMath::DegreesToRadians(Cup[I]*T));
            Rotate(Digits[I][0], Inward * Bend((86. + I*.75)*T) * Align);
            Rotate(Digits[I][1], Bend((99. + I)*T));
            Rotate(Digits[I][2], Bend(56.*T));
        }

        static const FName Thumb[] = {TEXT("thumb_01_r"), TEXT("thumb_02_r"), TEXT("thumb_03_r")};
        const FVector Bind[] = {{2.96,1.99,-.95}, {1.35,2.13,-1.05}, {1.68,1.81,-.72}};
        const FVector Fist[] = {{2.37,2.32,-1.65}, {-.25,1.58,-2.22}, {-2.33,.82,-.73}};
        const FVector Pinch[] = {{2.2,2.65,-1.33}, {.83,2.28,-1.12}, {-.69,2.26,-.84}};
        FQuat Parent = FQuat::Identity;
        for (int32 I = 0; I < 3; ++I)
        {
            const FQuat Closed = FQuat::FindBetweenVectors(Bind[I], Fist[I]);
            const FQuat Touch = FQuat::FindBetweenVectors(Bind[I], Pinch[I]);
            const FQuat Aim = FQuat::Slerp(FQuat::Slerp(FQuat::Identity, Closed,
                FMath::Lerp(FMath::SmoothStep(0., 1., Target.Grip),.52,Target.Point)), Touch, Target.Pinch);
            Rotate(Thumb[I], Parent.Inverse() * Aim);
            Parent = Aim;
        }
        return true;
    }
};
}

FAnimInstanceProxy* UJXArmAnimInstance::CreateAnimInstanceProxy()
{
    return new FArmProxy(this);
}

void UJXArmAnimInstance::DestroyAnimInstanceProxy(FAnimInstanceProxy* InProxy)
{
    delete static_cast<FArmProxy*>(InProxy);
}
