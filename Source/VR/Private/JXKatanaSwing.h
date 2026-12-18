#pragma once

#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "BoneIndices.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshSocket.h"

namespace JXKatana
{
inline FVector SampleSwing(const USkeletalMeshComponent& Mesh, const UAnimSequenceBase& Clip, double ReleaseTime)
{
    const auto* Sequence = Cast<UAnimSequence>(&Clip);
    const USkeleton* Skeleton = Clip.GetSkeleton();
    const USkeletalMesh* Asset = Mesh.GetSkeletalMeshAsset();
    const double Length = Clip.GetPlayLength();
    if (!Sequence || !Skeleton || !Asset || Asset->GetSkeleton() != Skeleton ||
        !FMath::IsFinite(Length) || Length <= 0. ||
        !FMath::IsFinite(ReleaseTime) || ReleaseTime < 0. || ReleaseTime > Length)
        return FVector::ZeroVector;

    // The Samurai mesh overrides both trail sockets on hand_r. Trail_End is the tip.
    const auto* Base = Mesh.GetSocketByName(TEXT("Trail_Start"));
    const auto* Tip = Mesh.GetSocketByName(TEXT("Trail_End"));
    if (!Base || !Tip || Base->BoneName != Tip->BoneName) return FVector::ZeroVector;
    const FReferenceSkeleton& Bones = Skeleton->GetReferenceSkeleton();
    const int32 Hand = Bones.FindBoneIndex(Tip->BoneName);
    if (Hand == INDEX_NONE) return FVector::ZeroVector;

    // Match JXPulseFlightAnim's root translation without disturbing the live pose or firing notifies.
    const auto SampleHand = [&](double Time)
    {
        const FAnimExtractContext Context(Time);
        FTransform Pose = FTransform::Identity;
        for (int32 I = Hand; I != INDEX_NONE; I = Bones.GetParentIndex(I))
        {
            const FTransform& Ref = Bones.GetRefBonePose()[I];
            FTransform Local = Ref;
            Sequence->GetBoneTransform(Local, FSkeletonPoseBoneIndex(I), Context, false);
            if (I == 0) Local.SetTranslation(Ref.GetTranslation());
            Pose *= Local;
        }
        return Pose;
    };

    constexpr double Step = 1. / 30.;
    const FVector Blade = SampleHand(ReleaseTime).TransformVector(Tip->RelativeLocation - Base->RelativeLocation);
    const FVector Before = SampleHand(FMath::Max(0., ReleaseTime - Step)).TransformPosition(Tip->RelativeLocation);
    const FVector After = SampleHand(FMath::Min(Length, ReleaseTime + Step)).TransformPosition(Tip->RelativeLocation);
    const FVector Normal = FVector::CrossProduct(Blade, After - Before);
    return Normal.ContainsNaN() ? FVector::ZeroVector : Normal.GetSafeNormal();
}
}
