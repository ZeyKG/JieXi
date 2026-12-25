#pragma once

#include "CoreMinimal.h"

// World units are centimetres. Normals on the UI face the player.
namespace JXPanelTouch
{
// A single 16:9 page. Only its world size changes, never the artwork or hit rectangles.
inline constexpr double PanelDepthCm = 68.;
inline constexpr double PanelWidthCm = 128.;
inline constexpr double ReachRadiusCm = PanelDepthCm + 2.;

// Take a snapshot when a surface opens. A glance down at the wrist or a
// tilted headset should not rotate the controls out of arm's reach.
inline FVector Facing(const FVector& ViewForward)
{
    const FRotator R = ViewForward.Rotation();
    return FRotator(FMath::Clamp(R.Pitch,-16.,6.),R.Yaw,0.).Vector();
}

// Focus changes, wall rescans and repeated attempts keep a stable reference.
// Only a new XR reference space invalidates a still-pending start pose.
inline bool CaptureStart(TOptional<FTransform>& Pose, uint32& Revision,
    const FTransform& View, uint32 CurrentRevision)
{
    if ((Pose.IsSet() && Revision==CurrentRevision) || !View.IsValid()) return false;
    Pose=View;
    Revision=CurrentRevision;
    return true;
}

struct FProjection
{
    FVector Point = FVector::ZeroVector;
    double DepthCm = 0.;
    bool Valid = false;
};

inline FProjection Project(const FVector& Eye, const FVector& Tip, const FVector& Center, const FVector& Normal)
{
    if (Tip.ContainsNaN() || Eye.ContainsNaN() || Center.ContainsNaN() || !Normal.IsNormalized()) return {};
    const double D = (Tip - Center) | Normal;
    const double Reach = (Eye - Tip) | Normal;
    if (Reach < 9. || D < -7. || ((Eye - Center) | Normal) <= 0.) return {};
    const FVector Direct = Tip - D * Normal;
    // A nearby pad should line up with the real fingertip. Farther away, a
    // seated player can aim at a corner without having to reach the surface.
    const double Blend = FMath::SmoothStep(4., 14., D);
    const FVector Aim = Tip + (Tip - Eye) * (D / Reach);
    return {FMath::Lerp(Direct, Aim, Blend), FMath::Min(D, 17.9), true};
}

// A fingertip aimed at the top corner of a wide flat page would otherwise
// need to travel >80 cm. Intersect its sight line with the artwork, but
// register contact on a rounded envelope fixed to the page's original pose.
// This keeps the whole layout flat and prevents head motion alone from
// pushing a hovering finger through the contact boundary.
inline FProjection ProjectPanel(const FVector& Eye, const FVector& Tip, const FVector& Center, const FVector& Normal)
{
    FProjection Out = Project(Eye, Tip, Center, Normal);
    if (!Out.Valid) return Out;
    const double Gap = (Tip - Center) | Normal;
    if (Gap <= 0.) return Out;
    const FVector Origin = Center + Normal * PanelDepthCm;
    const double Remaining = ReachRadiusCm - FVector::Distance(Tip, Origin);
    Out.DepthCm = FMath::Min(Out.DepthCm, FMath::Max(0., Remaining));
    const FVector Ray = Tip - Eye;
    const FVector OnArtwork = Tip + Ray * (Gap / -(Ray | Normal));
    Out.Point = FMath::Lerp(Out.Point, OnArtwork, FMath::SmoothStep(1., 2., Gap));
    return Out;
}

inline bool Pinched(double DistanceCm, bool bWasPinching)
{
    return DistanceCm >= 0. && DistanceCm <= (bWasPinching ? 3.5 : 2.4);
}

struct FResult
{
    bool Pressed = false;
    bool Contact = false;
    bool Hover = false;
};

// Keep one state per hand per panel. Do not turn a held pinch or an already
// touching finger into a click when focus, tracking or a page returns.
struct FTouch
{
    void Reset() { *this = FTouch{}; }
    bool IsPinching() const { return bPinching; }

    FResult Update(int32 Target, double DepthCm, bool bNowPinching, bool bTracked, float Dt)
    {
        if (!bTracked || !FMath::IsFinite(DepthCm))
        {
            Reset();
            return {};
        }
        if (Dt > .12f) Reset();
        const bool bHover = Target != INDEX_NONE && DepthCm >= -7. && DepthCm <= 18.;
        const bool bTouch = bHover && DepthCm <= 2.;
        const bool bSqueezed = bNowPinching && !bPinching && bKnown;
        // A physical press latches until withdrawal. Sliding sideways or
        // vibrating against the surface must not activate the next button.
        if (DepthCm >= 4.5 && !bNowPinching) bLatched = false;
        const bool bCrossed = bTouch && bKnown && LastDepth > 2. &&
            (LastTarget == Target || LastTarget == INDEX_NONE || LastDepth >= 4.5);
        if (!bTouch || LastTarget != Target) SideTime = 0.f;
        if (bTouch && bKnown && LastTarget == INDEX_NONE && LastDepth >= -3. && LastDepth <= 2.)
            bSideEntry = true;
        if (!bTouch || (LastTarget != INDEX_NONE && LastTarget != Target)) bSideEntry = false;
        if (bSideEntry && bTouch && DepthCm >= -3.) SideTime += FMath::Clamp(Dt, 0.f, .05f);
        const bool bClick = !bLatched && bHover &&
            (bSqueezed || (!bNowPinching && !bPinching && (bCrossed || SideTime >= .14f)));
        if (bNowPinching) { bSideEntry = false; SideTime = 0.f; }
        bLatched |= bClick;
        bKnown = true;
        bPinching = bNowPinching;
        LastDepth = DepthCm;
        LastTarget = bHover ? Target : INDEX_NONE;
        return {bClick, bHover && (DepthCm <= 3. || bNowPinching), bHover};
    }

private:
    int32 LastTarget = INDEX_NONE;
    double LastDepth = 0.;
    float SideTime = 0.f;
    bool bKnown = false, bLatched = false, bPinching = false, bSideEntry = false;
};
}
