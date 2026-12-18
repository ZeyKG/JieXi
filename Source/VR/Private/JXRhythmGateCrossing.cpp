#include "JXRhythmGateCrossing.h"

namespace
{
bool IsGateUsable(const FJXRhythmGateOpening& Gate)
{
    return !Gate.Plane.ContainsNaN() && Gate.Plane.GetRotation().IsNormalized()
        && !Gate.HalfSizeCm.ContainsNaN() && !Gate.BodyClearanceCm.ContainsNaN()
        && Gate.BodyClearanceCm.X >= 0. && Gate.BodyClearanceCm.Y >= 0.
        && Gate.HalfSizeCm.X > Gate.BodyClearanceCm.X && Gate.HalfSizeCm.Y > Gate.BodyClearanceCm.Y
        && FMath::IsFinite(Gate.ThresholdCm) && Gate.ThresholdCm > 0.
        && FMath::IsFinite(Gate.MaxStepCm) && Gate.MaxStepCm > 0.;
}

int32 StableGateSide(double Distance, double Threshold)
{
    if (Distance <= -Threshold) return -1;
    if (Distance >= Threshold) return 1;
    return 0;
}

bool FitsThroughGate(const FJXRhythmGateOpening& Gate, const FVector& GateLocalPoint)
{
    // The farthest corner of the body's projected bounds must fit inside the same ellipse as the aperture.
    const double WidthFraction = (FMath::Abs(GateLocalPoint.Y) + Gate.BodyClearanceCm.X) / Gate.HalfSizeCm.X;
    const double HeightFraction = (FMath::Abs(GateLocalPoint.Z) + Gate.BodyClearanceCm.Y) / Gate.HalfSizeCm.Y;
    return FMath::Square(WidthFraction) + FMath::Square(HeightFraction) <= 1.;
}

bool IsPathThroughOpening(const FJXRhythmGateOpening& Gate, const FVector& From, const FVector& To)
{
    const double DepthTravel = To.X - From.X;
    if (FMath::IsNearlyZero(DepthTravel))
    {
        return FitsThroughGate(Gate, From) && FitsThroughGate(Gate, To);
    }

    const double Near = (-Gate.ThresholdCm - From.X) / DepthTravel;
    const double Far = (Gate.ThresholdCm - From.X) / DepthTravel;
    const double Start = FMath::Max(0., FMath::Min(Near, Far));
    const double End = FMath::Min(1., FMath::Max(Near, Far));
    // The ellipse admits the entire clipped segment if both of its endpoints fit.
    return Start <= End && FitsThroughGate(Gate, FMath::Lerp(From, To, Start))
        && FitsThroughGate(Gate, FMath::Lerp(From, To, End));
}
}

EJXRhythmGateCrossing FJXRhythmGateCrossing::Sample(const FJXRhythmGateOpening& Opening,
    const FVector& BodyPosition, bool bInside, bool bTracked)
{
    if (!bTracked || BodyPosition.ContainsNaN() || !IsGateUsable(Opening))
    {
        Reset();
        return EJXRhythmGateCrossing::None;
    }

    const FVector Current = Opening.Plane.InverseTransformPositionNoScale(BodyPosition);
    const int32 CurrentSide = StableGateSide(Current.X, Opening.ThresholdCm);
    const FVector Before = PreviousBody;
    PreviousBody = BodyPosition;
    if (!bHasPrevious || FVector::DistSquared(Before, BodyPosition) > FMath::Square(Opening.MaxStepCm))
    {
        bHasPrevious = true;
        ArmedSide = CurrentSide;
        return EJXRhythmGateCrossing::None;
    }

    if (ArmedSide == 0 || ArmedSide == CurrentSide)
    {
        ArmedSide = CurrentSide;
        return EJXRhythmGateCrossing::None;
    }

    const FVector From = Opening.Plane.InverseTransformPositionNoScale(Before);
    if (!IsPathThroughOpening(Opening, From, Current))
    {
        ArmedSide = CurrentSide;
        return EJXRhythmGateCrossing::None;
    }

    if (CurrentSide == 0)
    {
        return EJXRhythmGateCrossing::None;
    }

    ArmedSide = CurrentSide;
    return bInside ? EJXRhythmGateCrossing::ExitWorld : EJXRhythmGateCrossing::EnterWorld;
}

void FJXRhythmGateCrossing::Reset()
{
    bHasPrevious = false;
    ArmedSide = 0;
}
