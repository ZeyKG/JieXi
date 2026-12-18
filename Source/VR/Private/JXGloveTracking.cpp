#include "JXGloveTracking.h"

#include "Engine/Engine.h"
#include "HeadMountedDisplayTypes.h"
#include "IXRTrackingSystem.h"
#include "JXHandTracking.h"

namespace JXGlovePose
{
constexpr float TrackingGrace = .12f;
constexpr float ReleaseGrace = .04f;

static FJXGloveTracking::FHandSample ReadHand(UObject* Context, IXRTrackingSystem& XR,
    EControllerHand Side, const FTransform& Origin, double UnitsPerCm, JXHandTracking::FSample& Hand)
{
    if (JXHandTracking::Sample(Context, Side, Origin, Hand))
    {
        // OpenXR has no elbow joint. The middle knuckle stays aligned with the palm
        // when the player closes a fist, whereas a fingertip curls back towards the wrist.
        const FVector& Wrist = Hand.JointLocations[static_cast<int32>(EHandKeypoint::Wrist)];
        const FVector& Knuckle = Hand.JointLocations[static_cast<int32>(EHandKeypoint::MiddleProximal)];
        if (Wrist.ContainsNaN() || Knuckle.ContainsNaN()) return {};
        const FVector Bone = Knuckle - Wrist;
        const double LengthCm = Bone.Size() / UnitsPerCm;
        if (LengthCm < 3. || LengthCm > 16.) return {};
        // Anchor between the palm and the middle knuckle, independent of finger curl.
        const FVector Offset = FMath::Lerp(Hand.PalmLocation, Knuckle, .30) - Wrist;
        FJXGloveTracking::FHandSample Sample{Wrist, Bone.GetSafeNormal(), Offset};
        const auto Joint=[&](EHandKeypoint K){return Hand.JointLocations[static_cast<int32>(K)];};
        const FVector Across=Joint(EHandKeypoint::IndexProximal)-Joint(EHandKeypoint::LittleProximal);
        const FVector Tip=Joint(EHandKeypoint::MiddleTip);
        if(!Across.ContainsNaN() && !Tip.ContainsNaN())
        {
            Sample.Back=(Across^Bone).GetSafeNormal()*(Side==EControllerHand::Right?1.:-1.);
            const double Reach=((Tip-Knuckle)|Sample.Axis)/Bone.Size();
            Sample.Curl=1.-FMath::SmoothStep(-.22,.95,Reach);
            Sample.Touch=(1.-FMath::SmoothStep(2.,5.,Hand.PinchDistanceCm))*(1.-Sample.Curl);
        }
        return Sample;
    }

    // Controller-only OpenXR sessions report grip poses instead of wrist joints.
    FXRMotionControllerState Grip;
    XR.GetMotionControllerState(Context, EXRSpaceType::UnrealWorldSpace, Side, EXRControllerPoseType::Grip, Grip);
    if (!Grip.bValid || Grip.TrackingStatus != ETrackingStatus::Tracked || Grip.ControllerLocation.ContainsNaN() ||
        Grip.ControllerRotation.ContainsNaN() || !Grip.ControllerRotation.IsNormalized()) return {};
    const FVector Axis = Grip.ControllerRotation.GetForwardVector();
    return {Grip.ControllerLocation - Axis * (6. * UnitsPerCm), Axis};
}

static bool InGuard(const FVector& Left, const FVector& Right, double MinUp, const FRotator& View, bool bHolding)
{
    // All distances are in physical cm relative to the eyes. Test verticality
    // against gravity, independent of headset tilt and the player's standing height.
    const FVector Span = Right - Left;
    const FVector Center = (Left + Right) * .5;
    const double Width = Span.Size2D();
    if (MinUp < (bHolding ? .65 : .80) ||
        FMath::Min(Left.Z, Right.Z) < (bHolding ? -43. : -36.) ||
        FMath::Max(Left.Z, Right.Z) > (bHolding ? 14. : 8.) ||
        FMath::Abs(Span.Z) > (bHolding ? 24. : 17.) ||
        Width < (bHolding ? 4. : 7.) || Width > (bHolding ? 59. : 50.)) return false;

    // A held pose belongs to the body. Looking sideways or behind, including
    // the motion of the eyes around the neck, must not turn off the guard.
    if (bHolding) return Center.Size2D() <= 59.;

    const auto InFront = [&](const FVector& Forward)
    {
        const FVector Lateral(-Forward.Y, Forward.X, 0.);
        return FVector::DotProduct(Span, Lateral) >= 6. &&
            FMath::Abs(FVector::DotProduct(Span, Forward)) <= 18. &&
            FMath::Abs(FVector::DotProduct(Center, Lateral)) <= 16. &&
            FMath::Min(FVector::DotProduct(Left, Forward), FVector::DotProduct(Right, Forward)) >= 7. &&
            FMath::Max(FVector::DotProduct(Left, Forward), FVector::DotProduct(Right, Forward)) <= 46.;
    };
    // For staggered hands use yaw. A square pair of fists also supplies its own
    // chest frame, allowing the player to start guarding with their head turned.
    return InFront(FRotator(0., View.Yaw, 0.).Vector()) || InFront(FVector(Span.Y, -Span.X, 0.) / Width);
}
}

void FJXGloveTracking::Reset()
{
    *this = FJXGloveTracking{};
}

void FJXGloveTracking::Update(UObject* Context, const FVector& Eye, const FRotator& View, float DeltaSeconds)
{
    IXRTrackingSystem* XR = GEngine ? GEngine->XRSystem.Get() : nullptr;
    const double Scale = XR ? XR->GetWorldToMetersScale() : 100.;
    FHandSample Samples[2];
    for(auto& Points:LiveJoints) Points.Reset();
    if (Context && XR && XR->GetSystemName() == FName(TEXT("OpenXR")) &&
        XR->IsTracking(IXRTrackingSystem::HMDDeviceId) && FMath::IsFinite(Scale) && Scale > UE_SMALL_NUMBER)
    {
        const FTransform Origin = XR->GetTrackingToWorldTransform();
        for(int32 Side=0; Side<2; ++Side)
        {
            JXHandTracking::FSample Hand;
            Samples[Side]=JXGlovePose::ReadHand(Context,*XR,Side?EControllerHand::Right:EControllerHand::Left,
                Origin,Scale/100.,Hand);
            if(!Samples[Side].Axis.IsNearlyZero() && Hand.JointLocations.Num()==EHandKeypointCount)
                LiveJoints[Side]=MoveTemp(Hand.JointLocations);
        }
    }
    UpdateSamples(Eye, View, DeltaSeconds, Samples[0], Samples[1], Scale);
}

void FJXGloveTracking::UpdateSamples(const FVector& Eye, const FRotator& View, float DeltaSeconds,
    const FHandSample& Left, const FHandSample& Right, double WorldToMeters)
{
    if (Eye.ContainsNaN() || View.ContainsNaN() || !FMath::IsFinite(DeltaSeconds) || DeltaSeconds < 0.f ||
        !FMath::IsFinite(WorldToMeters) || WorldToMeters <= UE_SMALL_NUMBER)
    {
        Reset();
        return;
    }
    const double CmPerUnit = 100. / WorldToMeters;
    UnitsPerCm = WorldToMeters / 100.;
    bool bBothFresh = true;
    for (int32 Side = 0; Side < 2; ++Side)
    {
        const FHandSample& Sample = Side == 0 ? Left : Right;
        if (Sample.Wrist.ContainsNaN() || Sample.Axis.ContainsNaN() || Sample.Axis.IsNearlyZero() ||
            FVector::Dist(Sample.Wrist, Eye) * CmPerUnit > 130.)
        {
            bBothFresh = false;
            LostSeconds[Side] += DeltaSeconds;
            if (LostSeconds[Side] >= JXGlovePose::TrackingGrace) bValid[Side] = false;
            continue;
        }
        LostSeconds[Side] = 0.f;
        bValid[Side] = true;
        Wrist[Side] = Sample.Wrist;
        Dorsal[Side] = Sample.Back;
        Grip[Side] = Sample.Curl;
        Pinch[Side] = Sample.Touch;
        Axis[Side] = Sample.Axis.GetSafeNormal();
        // For controllers the grip is exactly 6 cm ahead of the estimated wrist.
        const double OffsetCm = Sample.FistOffset.ContainsNaN() ? 0. : Sample.FistOffset.Size() * CmPerUnit;
        FistCenter[Side] = Sample.Wrist + (OffsetCm >= 3. && OffsetCm <= 13. ?
            Sample.FistOffset : Axis[Side] * (6. * UnitsPerCm));
    }

    // A cached wrist can bridge a momentary occlusion, never start a new block.
    if (!bValid[0] || !bValid[1] || (!bRaised && !bBothFresh))
    {
        bRaised = false;
        LoweredSeconds = 0.f;
        return;
    }
    if (JXGlovePose::InGuard((Wrist[0] - Eye) * CmPerUnit, (Wrist[1] - Eye) * CmPerUnit,
        FMath::Min(Axis[0].Z, Axis[1].Z), View, bRaised))
    {
        bRaised = true;
        LoweredSeconds = 0.f;
    }
    else if (bRaised)
    {
        LoweredSeconds += DeltaSeconds;
        if (LoweredSeconds >= JXGlovePose::ReleaseGrace) bRaised = false;
    }
}
