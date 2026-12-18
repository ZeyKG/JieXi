#include "JXCityMageAnimInstance.h"

#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimNodeBase.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimationPoseData.h"
#include "AnimationRuntime.h"
#include "BoneContainer.h"
#include "ReferenceSkeleton.h"

namespace
{
void SampleCityMagePose(const FJXCityMagePoseSample& Sample, FPoseContext& Context)
{
    Context.ResetToRefPose();
    FAnimationPoseData Data(Context);
    Sample.Clip->GetAnimationPose(Data, FAnimExtractContext(Sample.Seconds, false));
    // World movement, including the cosmetic defeat descent, is applied by the presentation owner.
    const FCompactPoseBoneIndex Root(0);
    FTransform& SampleRoot = Context.Pose[Root];
    const FVector Reference = Context.Pose.GetBoneContainer().GetRefPoseTransform(Root).GetTranslation();
    SampleRoot.SetTranslation(Reference);
}

FCompactPoseBoneIndex MageBone(const FBoneContainer& Bones, FName Name)
{
    const int32 Index = Bones.GetReferenceSkeleton().FindBoneIndex(Name);
    return Index == INDEX_NONE ? FCompactPoseBoneIndex() : Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Index));
}

void RotateMageBone(FCompactPose& Pose, FCompactPoseBoneIndex Bone, const FQuat& Local, double Weight)
{
    FTransform& Transform = Pose[Bone];
    Transform.SetRotation(FQuat::Slerp(Transform.GetRotation(), Local, Weight).GetNormalized());
}

// These are phase offsets, not elapsed seconds. Changing the car's windup
// curve still keeps the fingers, elbow and shoulder in sync with the car.
struct FMageThrowGesture
{
    explicit FMageThrowGesture(const FJXCityMageThrowPose& Input)
        : Target(Input), Side(Input.bLeft ? -1. : 1.)
    {
        const double T = Target.Phase;
        Weight = FMath::Clamp(double(Target.Weight), 0., 1.) * (1. - FMath::SmoothStep(4.13, 5., T));
        Shoulder = Weight * FMath::SmoothStep(.0, .22, T);
        Arm = Weight * FMath::SmoothStep(.035, .285, T);
        Wrist = Weight * FMath::SmoothStep(.075, .315, T);
        Gather = FMath::SmoothStep(.28, .82, T) - FMath::SmoothStep(.82, 1.18, T);
        Lift = FMath::SmoothStep(1., 2., T);
        Load = FMath::SmoothStep(2., 3., T);
        Drive = FMath::SmoothStep(2.94, 3.88, T);
        Extend = FMath::SmoothStep(3.12, 4., T);
        Follow = FMath::SmoothStep(4., 4.46, T);
    }

    const FJXCityMageThrowPose& Target;
    double Side, Weight, Shoulder, Arm, Wrist, Gather, Lift, Load, Drive, Extend, Follow;

    double BearingTo(const FRotator& Car, const FRotator& Aim) const
    {
        const double Relative = Side * FRotator::NormalizeAxis(Car.Yaw - Aim.Yaw);
        // During a long mark the moving mage can pass in front of a car.
        // Keep approaching the same shoulder limit on both sides of ±180°.
        return FMath::Lerp(FMath::Clamp(Relative, -25., 156.), 156., FMath::SmoothStep(90., 156., -Relative));
    }
};

void AnimateMageFingers(FCompactPose& Pose, const FMageThrowGesture& Gesture)
{
    static const FName Tips[2][5] = {
        {TEXT("Thumb03_R"), TEXT("Index03_R"), TEXT("Middle03_R"), TEXT("Ring03_R"), TEXT("Pinky03_R")},
        {TEXT("Thumb03_L"), TEXT("Index03_L"), TEXT("Middle03_L"), TEXT("Ring03_L"), TEXT("Pinky03_L")}
    };
    const FBoneContainer& Bones = Pose.GetBoneContainer();
    for (int32 Digit = 0; Digit < 5; ++Digit)
    {
        FCompactPoseBoneIndex Bone = MageBone(Bones, Tips[Gesture.Target.bLeft ? 1 : 0][Digit]);
        // The little finger closes first and opens last. The thumb opposes
        // the other four digits using its own reference joint orientation.
        const double T = Gesture.Target.Phase - .024 * Digit;
        const double Grip = FMath::SmoothStep(1.93, 2.85, T + .055 * Digit) - FMath::SmoothStep(3.34, 3.98, T);
        const double Relax = 1. - FMath::SmoothStep(.86, 1.13, T) + FMath::SmoothStep(4.12, 4.58, T);
        const double Curl = (Digit == 0 ? .52 : .82 + .075 * Digit)
            * (32. * Grip + 10. * Relax + (Digit == 1 ? 0. : 9.) * Gesture.Gather);
        for (int32 Joint = 2; Joint >= 0 && Bone.IsValid(); --Joint)
        {
            const double Spread = Joint == 0 && Digit > 0 ? Gesture.Side * (2.5 - Digit) * 5. * (1. - Grip) : 0.;
            const FQuat Local = Bones.GetRefPoseTransform(Bone).GetRotation()
                * FQuat(FVector::UpVector, FMath::DegreesToRadians(Spread))
                * FQuat(FVector::ForwardVector, FMath::DegreesToRadians(-Curl * (Joint == 1 ? 1.4 : 1.)));
            RotateMageBone(Pose, Bone, Local, Gesture.Wrist);
            Bone = Bones.GetParentBoneIndex(Bone);
        }
    }
}

void AnimateMageArm(FCompactPose& Pose, const FTransform& ChestCS, const FMageThrowGesture& G)
{
    if (G.Shoulder <= UE_SMALL_NUMBER) return;
    const FBoneContainer& Bones = Pose.GetBoneContainer();
    const FCompactPoseBoneIndex Hand = MageBone(Bones, G.Target.bLeft ? TEXT("Hand_L") : TEXT("Hand_R"));
    if (!Hand.IsValid()) return; // The evaluated LOD can omit distal bones.
    const FCompactPoseBoneIndex Forearm = Bones.GetParentBoneIndex(Hand);
    const FCompactPoseBoneIndex UpperArm = Bones.GetParentBoneIndex(Forearm);
    const FCompactPoseBoneIndex Clavicle = Bones.GetParentBoneIndex(UpperArm);

    // Rotate the shoulder girdle first. The subsequent reach is relative
    // to the moving shoulder, so the hand stays on target as the body turns.
    const double Raise = 6. + 11. * G.Lift + 6. * G.Load - 14. * G.Drive - 6. * G.Follow;
    const double Forward = 6. - 22. * G.Load + 38. * G.Drive;
    const FQuat ShoulderGoal = FQuat(FVector::RightVector, FMath::DegreesToRadians(G.Side * Forward))
        * FQuat(FVector::UpVector, FMath::DegreesToRadians(G.Side * Raise))
        * Bones.GetRefPoseTransform(Clavicle).GetRotation();
    RotateMageBone(Pose, Clavicle, ShoulderGoal, G.Shoulder);
    const FTransform ClavicleCS = Pose[Clavicle] * ChestCS;
    const FVector ShoulderCS = ClavicleCS.TransformPosition(Pose[UpperArm].GetTranslation());
    const FRotator Car = (G.Target.CarCS - ShoulderCS).Rotation();
    const FRotator Aim = (G.Target.PlayerCS - ShoulderCS).Rotation();

    // Draw along an arc on the casting side, then lead the wrist with the
    // elbow. Interpolating angles avoids folding the arm through the chest
    // when the car starts well behind the magician.
    const double Bearing = G.BearingTo(Car, Aim);
    const double Sweep = FMath::SmoothStep(3., 4., G.Target.Phase);
    const double Yaw = Aim.Yaw + G.Side * FMath::Lerp(FMath::Lerp(Bearing, 93., G.Load), -5. * G.Follow, Sweep);
    const double Elevation = FMath::Clamp(Car.Pitch, -52., 54.) + 12. * G.Lift;
    const double Pitch = FMath::Lerp(FMath::Lerp(Elevation, 21., G.Load), Aim.Pitch - 11. * G.Follow, Sweep);
    const FQuat AimFrame = FRotator(Pitch, Yaw, 0.).Quaternion();
    const FVector Direction = AimFrame.GetForwardVector();
    const FVector Outside = AimFrame.GetRightVector() * G.Side;
    const FVector Up = AimFrame.GetUpVector();
    const FVector ElbowPole = (Outside * (.26 + .54 * G.Load - .46 * G.Extend) - Up).GetSafeNormal();

    // SK_Magician has different link lengths on each side. Solve a virtual
    // wrist target short of full extension without scaling either arm.
    const double A = Pose[Forearm].GetTranslation().Size();
    const double B = Pose[Hand].GetTranslation().Size();
    if (FMath::Min(A, B) <= UE_SMALL_NUMBER) return;
    const double Reach = .905 + .042 * G.Gather + .035 * G.Lift - .295 * G.Load + .33 * G.Extend - .046 * G.Follow;
    const double Radius = (A + B) * Reach;
    const double Cos = FMath::Clamp((A * A + Radius * Radius - B * B) / (2. * A * Radius), -1., 1.);
    const FVector Upper = Direction * Cos + ElbowPole * FMath::Sqrt(1. - Cos * Cos);
    const FVector Lower = (Direction * Radius - Upper * A).GetSafeNormal();
    // Both arms extend along local -Y, flex around -X and have the palm
    // normal on +Z. The rig has different forearm rolls at the two wrists.
    const FQuat UpperGoal = FRotationMatrix::MakeFromYZ(-Upper, Lower).ToQuat();
    const FQuat BendFrame = FRotationMatrix::MakeFromYZ(-Lower, -Upper).ToQuat();
    const FQuat ForearmGoal = BendFrame * FQuat(FVector::RightVector,
        FMath::DegreesToRadians(G.Target.bLeft ? 134. : -54.));
    RotateMageBone(Pose, UpperArm, ClavicleCS.GetRotation().Inverse() * UpperGoal, G.Arm);
    RotateMageBone(Pose, Forearm, UpperGoal.Inverse() * ForearmGoal, G.Arm);

    const double T = G.Target.Phase;
    const double TurnPalm = FMath::SmoothStep(1., 1.29, T) - .68 * G.Load
        + .68 * FMath::SmoothStep(3.3, 4.05, T) - .62 * G.Follow;
    const FQuat Neutral = ForearmGoal * Bones.GetRefPoseTransform(Hand).GetRotation()
        * FQuat(FVector::ForwardVector, FMath::DegreesToRadians(6.));
    // Point first, then turn the palm to face the vehicle. As the wrist
    // rises above the target line, tilt the palm down to keep tracking it.
    const FQuat Point = FRotationMatrix::MakeFromYZ(-Direction, Neutral.GetAxisZ()).ToQuat();
    const FQuat Ready = FQuat::Slerp(Point, Neutral, G.Load);
    const FVector Palm = Direction - Up * (.26 * G.Lift - .13 * G.Extend);
    const FQuat Open = FRotationMatrix::MakeFromZY(Palm, -Up - .48 * Outside).ToQuat();
    const FQuat HandGoal = FQuat::Slerp(Ready, Open, TurnPalm);
    RotateMageBone(Pose, Hand, ForearmGoal.Inverse() * HandGoal, G.Wrist);
    AnimateMageFingers(Pose, G);
}

void ApplyMageThrows(FCompactPose& Pose, const FJXCityMageThrowPose (&Inputs)[2])
{
    if (Inputs[0].Weight <= 0.f && Inputs[1].Weight <= 0.f) return;
    const FBoneContainer& Bones = Pose.GetBoneContainer();
    const FCompactPoseBoneIndex Chest = MageBone(Bones, TEXT("Chest"));
    if (!Chest.IsValid()) return;
    const FCompactPoseBoneIndex Spine = Bones.GetParentBoneIndex(Chest);
    const FCompactPoseBoneIndex Pelvis = Bones.GetParentBoneIndex(Spine);
    const FTransform& RootCS = Pose[Bones.GetParentBoneIndex(Pelvis)];
    const FTransform PelvisCS = Pose[Pelvis] * RootCS;
    const FTransform BaseChestCS = Pose[Chest] * Pose[Spine] * PelvisCS;
    const FMageThrowGesture Gestures[] = {FMageThrowGesture(Inputs[0]), FMageThrowGesture(Inputs[1])};

    // On close beats the idle hand may already be marking the next car.
    // Give the casting hand priority over the torso, without switching
    // ownership abruptly or suppressing the other hand's independent IK.
    FRotator Body = FRotator::ZeroRotator;
    FRotator Look = FRotator::ZeroRotator;
    double Total = 0., Strength = 0.;
    for (const FMageThrowGesture& G : Gestures)
    {
        if (G.Shoulder <= UE_SMALL_NUMBER) continue;
        const FRotator Car = (G.Target.CarCS - BaseChestCS.GetLocation() - 18. * FVector::UpVector).Rotation();
        const FRotator Aim = (G.Target.PlayerCS - BaseChestCS.GetLocation()).Rotation();
        const double Bearing = G.BearingTo(Car, Aim);
        const double Priority = G.Shoulder * (1. + 2. * G.Lift + 4. * G.Load + 4. * G.Drive);
        const double Twist = FMath::Lerp(FMath::Lerp(Bearing * .38, 58., G.Load), -24. - 6. * G.Follow, G.Drive);
        const double Lean = 3. - 2. * G.Gather + 9. * G.Lift + 7. * G.Load - 37. * G.Drive;
        const double Roll = G.Side * (-4. - 5. * G.Load + 16. * G.Drive);
        Body += FRotator(Lean, Aim.Yaw + G.Side * Twist, Roll) * Priority;
        Look += FRotator(FMath::Clamp(FMath::Lerp(Car.Pitch, Aim.Pitch, G.Load), -35., 28.),
            Aim.Yaw + G.Side * Bearing * .65 * (1. - G.Load), Roll * .28) * Priority;
        Total += Priority;
        Strength = FMath::Max(Strength, G.Shoulder);
    }
    if (Total <= UE_SMALL_NUMBER) return;
    const FQuat Upright = FRotationMatrix::MakeFromYZ(-FVector::UpVector, FVector::ForwardVector).ToQuat();
    const FQuat ChestGoal = (Body * (1. / Total)).Quaternion() * Upright;
    const FQuat PelvisGoal = FQuat::Slerp(PelvisCS.GetRotation(), ChestGoal, .37);
    const FQuat SpineGoal = FQuat::Slerp(PelvisGoal, ChestGoal, .48);
    RotateMageBone(Pose, Pelvis, RootCS.GetRotation().Inverse() * PelvisGoal, Strength);
    RotateMageBone(Pose, Spine, PelvisGoal.Inverse() * SpineGoal, Strength);
    RotateMageBone(Pose, Chest, SpineGoal.Inverse() * ChestGoal, Strength);
    const FCompactPoseBoneIndex Neck = MageBone(Bones, TEXT("Neck"));
    if (Neck.IsValid())
        RotateMageBone(Pose, Neck, ChestGoal.Inverse() * (Look * (1. / Total)).Quaternion() * Upright, Strength);
    const FTransform ChestCS = Pose[Chest] * Pose[Spine] * Pose[Pelvis] * RootCS;
    for (const FMageThrowGesture& G : Gestures)
        AnimateMageArm(Pose, ChestCS, G);
}
}

struct FJXCityMageAnimProxy final : FAnimInstanceProxy
{
    explicit FJXCityMageAnimProxy(UAnimInstance* Owner) : FAnimInstanceProxy(Owner) {}

    void PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds) override
    {
        FAnimInstanceProxy::PreUpdate(InAnimInstance, DeltaSeconds);
        const auto* Instance = CastChecked<UJXCityMageAnimInstance>(InAnimInstance);
        Poses = Instance->BlendedPoses;
#if PLATFORM_ANDROID
        // ES3.1 applies dense morph deltas on the CPU. Hold just the shape
        // curves briefly. Bone animation, throws and hits still run every frame.
        MorphAge+=DeltaSeconds;
#endif
        // Copy only plain data to the animation worker. Blend a cancelled
        // cast away briefly without time-filtering the 170 ms release.
        for (int32 Slot = 0; Slot < 2; ++Slot)
        {
            const FJXCityMageThrowPose& Request = Instance->ThrowPoses[Slot];
            FJXCityMageThrowPose& Cached = Throws[Slot];
            if (Request.Weight <= 0.f && Cached.Weight > 0.f)
                Cached.Weight = FMath::Max(0.f, Cached.Weight - DeltaSeconds * 8.f);
            else
                Cached = Request;
        }
    }

    void FinishPose(FPoseContext& Output)
    {
#if PLATFORM_ANDROID
        if (MorphAge>=1.f/12.f || !bHaveCurves)
        {
            HeldCurves.CopyFrom(Output.Curve);
            bHaveCurves=true;
            MorphAge=0.f;
        }
        else Output.Curve.CopyFrom(HeldCurves);
#endif
        ApplyMageThrows(Output.Pose, Throws);
    }

#if PLATFORM_ANDROID
    FBlendedHeapCurve HeldCurves;
    bool bHaveCurves=false;
    float MorphAge=0.f;
#endif
    bool Evaluate(FPoseContext& Output) override
    {
        if (Poses.IsEmpty()) return false;
        if (Poses.Num() == 1)
        {
            SampleCityMagePose(Poses[0], Output);
            FinishPose(Output);
            return true;
        }
        TArray<FCompactPose, TInlineAllocator<8>> CompactPoses;
        TArray<FBlendedCurve, TInlineAllocator<8>> Curves;
        TArray<UE::Anim::FStackAttributeContainer, TInlineAllocator<8>> Attributes;
        TArray<float, TInlineAllocator<8>> Weights;
        for (const FJXCityMagePoseSample& Sample : Poses)
        {
            FPoseContext Context(Output);
            SampleCityMagePose(Sample, Context);
            CompactPoses.Add(MoveTemp(Context.Pose));
            Curves.Add(MoveTemp(Context.Curve));
            Attributes.Add(MoveTemp(Context.CustomAttributes));
            Weights.Add(Sample.Weight);
        }
        FAnimationPoseData OutputData(Output);
        FAnimationRuntime::BlendPosesTogether(CompactPoses, Curves, Attributes, Weights, OutputData);
        FinishPose(Output);
        return true;
    }

    TArray<FJXCityMagePoseSample, TInlineAllocator<8>> Poses;
    FJXCityMageThrowPose Throws[2];
};

void UJXCityMageAnimInstance::SetThrowPose(const FJXCityMageThrowPose& Pose)
{
    ThrowPoses[Pose.bLeft ? 1 : 0] = Pose;
}

void UJXCityMageAnimInstance::SetPoseFrame(TConstArrayView<FJXCityMagePoseSample> Target, double ElapsedSeconds)
{
    if (Target.IsEmpty()) return;
    // Retain faded inputs across comparisons so an interrupted cast or a second hit keeps the last rendered pose.
    const float Alpha = BlendedPoses.IsEmpty() ? 1.f : float(1. - FMath::Exp(-22. * ElapsedSeconds));
    const auto SameMotion = [](const FJXCityMagePoseSample& A, const FJXCityMagePoseSample& B)
    {
        return A.Clip == B.Clip && A.Motion == B.Motion;
    };
    for (FJXCityMagePoseSample& Existing : BlendedPoses)
    {
        const FJXCityMagePoseSample* Wanted = Target.FindByPredicate([&](const auto& Sample)
        {
            return SameMotion(Existing, Sample);
        });
        Existing.Weight = FMath::Lerp(Existing.Weight, Wanted ? Wanted->Weight : 0.f, Alpha);
        if (Wanted) Existing.Seconds = Wanted->Seconds;
    }
    for (const FJXCityMagePoseSample& Wanted : Target)
        if (!BlendedPoses.ContainsByPredicate([&](const auto& Sample){ return SameMotion(Wanted, Sample); }))
        {
            FJXCityMagePoseSample Sample = Wanted;
            Sample.Weight *= Alpha;
            BlendedPoses.Add(Sample);
        }
    BlendedPoses.RemoveAll([](const auto& Sample){ return Sample.Weight < .001f; });
    float Total = 0.f;
    for (const FJXCityMagePoseSample& Sample : BlendedPoses) Total += Sample.Weight;
    if (Total > UE_SMALL_NUMBER)
        for (FJXCityMagePoseSample& Sample : BlendedPoses) Sample.Weight /= Total;
}

FAnimInstanceProxy* UJXCityMageAnimInstance::CreateAnimInstanceProxy()
{
    return new FJXCityMageAnimProxy(this);
}

void UJXCityMageAnimInstance::DestroyAnimInstanceProxy(FAnimInstanceProxy* InProxy)
{
    delete static_cast<FJXCityMageAnimProxy*>(InProxy);
}
