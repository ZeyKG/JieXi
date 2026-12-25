#include "JXGloveTracking.h"

#include "Engine/Engine.h"
#include "HeadMountedDisplayTypes.h"
#include "IXRTrackingSystem.h"
#include "JXHandTracking.h"
#include "JXPicoGuard.h"

namespace JXGlovePose
{
constexpr float TrackingGrace = .12f;
constexpr float ReleaseGrace = .04f;
constexpr float ThrowTurnGrace = .16f;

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
    FJXGloveTracking::FHandSample Controller{Grip.ControllerLocation - Axis * (6. * UnitsPerCm), Axis};
    Controller.bController = true;
    return Controller;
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

bool FJXGloveTracking::IsPushPose(int32 Side, const FVector& Forward) const
{
    // Back points away from the palm on both hands. Allow a relaxed spread of fingers.
    return IsFresh(Side) && Grip[Side] >= 0. && Grip[Side] < .4 && Pinch[Side] < .5 &&
        (-Dorsal[Side] | Forward) >= .58;
}

bool FJXGloveTracking::IsCupPose(int32 Side) const
{
    return IsFresh(Side) && Grip[Side] >= 0. && Grip[Side] < .75 && Pinch[Side] < .5 &&
        -Dorsal[Side].Z >= (bPalmReach ? .62 : .42);
}

bool FJXGloveTracking::IsCradling(int32 Side) const
{
    // The PICO palm orb is a visual pose. Recovery after a shot is handled
    // by the held effect's own hide/gather animation.
    if (bPalmReach) return IsCupPose(Side);
    return IsFresh(Side) && !Attacks[Side].bExtended &&
        (IsCupPose(Side) || Attacks[Side].CarrySeconds > 0.f);
}

void FJXGloveTracking::ResetAttack(int32 Side)
{
    if (Side >= 0 && Side < 2) Attacks[Side] = {};
}

bool FJXGloveTracking::Attack(int32 Side, EGesture Gesture, const FVector& Eye, const FVector& Forward, float Dt)
{
    if (!IsFresh(Side) || bRaised || !(Dt > 0.f && Dt <= .12f) || Eye.ContainsNaN() ||
        Forward.ContainsNaN() || Forward.IsNearlyZero())
    {
        ResetAttack(Side);
        return false;
    }
    FAttackState& State = Attacks[Side];
    if (State.Gesture != Gesture)
    {
        State = {};
        State.Gesture = Gesture;
    }
    const FVector Relative = (Wrist[Side] - Eye) / UnitsPerCm;
    const double Depth = Relative | Forward;
    if (Gesture == EGesture::Throw && bPalmReach && !bSeenHand) return false;
    if (Gesture == EGesture::Punch || !bSeenHand)
        return State.Punch.Strike(Depth, Dt);

    // Project the displacement, not the difference of two depths measured at different
    // head angles. Looking around or walking with the hand held still cannot cast.
    const bool bThrow = Gesture == EGesture::Throw;
    const bool bWaterReach = bThrow && bPalmReach;
    // Physical centimetres in the horizontal direction of the throw. Allow
    // short arms and slow reaches; neither palm rotation nor speed arms a shot.
    constexpr double WaterStrokeCm = 12.;
    constexpr double WaterRoomStrokeCm = 8.;
    constexpr double WaterDepthCm = 30.;
    constexpr double WaterReturnCm = 8.;
    const FVector Step = Relative - State.PreviousCm;
    State.PreviousCm = Relative;
    const FVector RoomWristCm = bWaterReach ? Wrist[Side] / UnitsPerCm : FVector::ZeroVector;
    const FVector RoomStep = RoomWristCm - State.PreviousWaterWristCm;
    State.PreviousWaterWristCm = RoomWristCm;
    if (!State.bValid || Step.SizeSquared() > FMath::Square(FMath::Min(24., 8. + 700. * Dt)))
    {
        State.bValid = true;
        State.TravelCm = 0.;
        State.WaterRoomTravelCm = 0.;
        State.CarrySeconds = bThrow && !bWaterReach && IsCupPose(Side) ? JXGlovePose::ThrowTurnGrace : 0.f;
        return false;
    }
    // Raising the palm while looking down should not count as extending it.
    const FVector StrokeAxis = bWaterReach ? Forward.GetSafeNormal2D() : Forward;
    const double Advance = Step | StrokeAxis;
    if (State.bExtended)
    {
        State.TravelCm = FMath::Max(0., State.TravelCm - Advance);
        if (State.TravelCm < (bWaterReach ? WaterReturnCm : 7.)) return false;
        State.bExtended = false;
        State.TravelCm = 0.;
    }

    if (bWaterReach)
    {
        // Accept a relaxed or open hand in any orientation. A closed fist
        // must not bank movement for a release as the player lowers guard.
        if (!(Grip[Side] >= 0. && Grip[Side] < .85) ||
            JXPicoGuard::Closed(LiveJoints[Side], Axis[Side], false))
        {
            State.TravelCm = 0.;
            State.WaterRoomTravelCm = 0.;
            return false;
        }
        // A normal quick reach may fit in one tracked frame at low FPS.
        // Count its full displacement after the tracking-jump filter above.
        // Use both reference frames. Leaning back increases relative depth
        // without moving the wrist, walking forward does the opposite.
        const double WristDepthCm = Relative | StrokeAxis;
        const double RoomAdvance = RoomStep | StrokeAxis;
        const double AvailableCm = WristDepthCm - (WaterDepthCm - WaterStrokeCm);
        State.TravelCm = FMath::Max(0., FMath::Min(AvailableCm, State.TravelCm + Advance));
        State.WaterRoomTravelCm = FMath::Clamp(State.WaterRoomTravelCm + RoomAdvance, 0., State.TravelCm);
        if (State.TravelCm < WaterStrokeCm || State.WaterRoomTravelCm < WaterRoomStrokeCm ||
            WristDepthCm < WaterDepthCm || Advance <= 0. || RoomAdvance <= 0.) return false;
#if PLATFORM_ANDROID && !UE_BUILD_SHIPPING
        UE_LOG(LogTemp,Display,TEXT("JX_WATER stroke hand=%d travelCm=%.2f roomCm=%.2f depthCm=%.2f"),
            Side,State.TravelCm,State.WaterRoomTravelCm,WristDepthCm);
#endif
        State.WaterRoomTravelCm = 0.;
        State.bExtended = true;
        State.TravelCm = 0.;
        return true;
    }
    if (bThrow)
    {
        // Arm on an upturned, loosely cupped palm. Briefly keep the ball while the
        // wrist turns over on release. A forward punch cannot start this interval.
        if (IsCupPose(Side)) State.CarrySeconds = JXGlovePose::ThrowTurnGrace;
        else if (Grip[Side] < 0. || Grip[Side] >= .75 || Pinch[Side] >= .5 || Dorsal[Side].IsNearlyZero())
            State.CarrySeconds = 0.f;
        else State.CarrySeconds = FMath::Max(0.f, State.CarrySeconds - Dt);
    }
    if (bThrow ? State.CarrySeconds <= 0.f : !IsPushPose(Side, Forward))
    {
        State.TravelCm = 0.;
        return false;
    }

    // At least two moving frames per cast. A toss needs a fast, open-hand release,
    // while a flame push can be deliberate. No fixed cooldown on alternate hands.
    State.TravelCm = FMath::Max(0., State.TravelCm + FMath::Min(7., Advance) - 18. * Dt);
    if (State.TravelCm < 9. || Depth < 21. || Advance < (bThrow ? 80. : 40.) * Dt ||
        (bThrow && Grip[Side] > .48)) return false;
    State.bExtended = true;
    State.TravelCm = 0.;
    State.CarrySeconds = 0.f;
    return true;
}

void FJXGloveTracking::Update(UObject* Context, const FVector& Eye, const FRotator& View, float DeltaSeconds,
    EGesture Gesture)
{
    IXRTrackingSystem* XR = GEngine ? GEngine->XRSystem.Get() : nullptr;
    const double Scale = XR ? XR->GetWorldToMetersScale() : 100.;
    FHandSample Samples[2];
    for(auto& Points:LiveJoints) Points.Reset();
    for(auto& Radii:LiveRadii) Radii.Reset();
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
            {
                LiveJoints[Side]=MoveTemp(Hand.JointLocations);
                LiveRadii[Side]=MoveTemp(Hand.JointRadii);
            }
        }
    }
    UpdateSamples(Eye, View, DeltaSeconds, Samples[0], Samples[1], Scale, Gesture);
}

void FJXGloveTracking::UpdateSamples(const FVector& Eye, const FRotator& View, float DeltaSeconds,
    const FHandSample& Left, const FHandSample& Right, double WorldToMeters, EGesture Gesture)
{
    if (Eye.ContainsNaN() || View.ContainsNaN() || !FMath::IsFinite(DeltaSeconds) || DeltaSeconds < 0.f ||
        !FMath::IsFinite(WorldToMeters) || WorldToMeters <= UE_SMALL_NUMBER)
    {
        Reset();
        return;
    }
    const double CmPerUnit = 100. / WorldToMeters;
    UnitsPerCm = WorldToMeters / 100.;
    CastAim.Reset();
    if (Gesture != EGesture::Punch) CastAim = Eye + View.Vector() * (200. * UnitsPerCm);
    // Some runtimes return an emulated grip when joints disappear. Only a session
    // with no skeletal hands can use the controller-only fallback.
    if (!bSeenHand && ((!Left.bController && !Left.Axis.IsNearlyZero()) ||
                       (!Right.bController && !Right.Axis.IsNearlyZero())))
    {
        bSeenHand = true;
        ResetAttack(0);
        ResetAttack(1);
    }
    bool bBothFresh = true;
    for (int32 Side = 0; Side < 2; ++Side)
    {
        const FHandSample& Sample = Side == 0 ? Left : Right;
        if ((bSeenHand && Sample.bController) || Sample.Wrist.ContainsNaN() || Sample.Axis.ContainsNaN() || Sample.Axis.IsNearlyZero() ||
            FVector::Dist(Sample.Wrist, Eye) * CmPerUnit > 130.)
        {
            bBothFresh = false;
            ResetAttack(Side);
            LostSeconds[Side] = FMath::Max(UE_SMALL_NUMBER, LostSeconds[Side] + DeltaSeconds);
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
#if PLATFORM_ANDROID
    // Identical across all four elements and practice. A controller grip
    // does not supply knuckles or a reliable dorsum normal.
    const bool bCanGuard=bBothFresh &&
        JXPicoGuard::Closed(LiveJoints[0],Axis[0],bRaised) &&
        JXPicoGuard::Closed(LiveJoints[1],Axis[1],bRaised) &&
        JXPicoGuard::FacingOut(Wrist[0]-Eye,Wrist[1]-Eye,Dorsal[0],Dorsal[1],bRaised);
#else
    const bool bCanGuard=!((Gesture != EGesture::Punch && (IsPushPose(0, View.Vector()) || IsPushPose(1, View.Vector()))) ||
        (Gesture == EGesture::Throw && (IsCradling(0) || IsCradling(1))));
#endif
    if (bCanGuard && JXGlovePose::InGuard((Wrist[0] - Eye) * CmPerUnit, (Wrist[1] - Eye) * CmPerUnit,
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
