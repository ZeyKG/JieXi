#pragma once

#include "Algo/BinarySearch.h"
#include "Math/Box2D.h"
#include "JXXRInteraction.h"

namespace JXWallCueLayout
{
enum class ELane : uint8 { Defense, Attack, Heavy };
enum class EPromptKind : uint8 { Guard, Punch, DoublePunch, HeavyIncoming };

constexpr EPromptKind RecordedPromptKind(int32 Lane)
{
    switch (Lane)
    {
    case 1: return EPromptKind::Punch;
    case 2: return EPromptKind::HeavyIncoming;
    default: return EPromptKind::Guard;
    }
}

constexpr ELane LaneFor(EPromptKind Kind)
{
    switch (Kind)
    {
    case EPromptKind::Guard: return ELane::Defense;
    case EPromptKind::Punch: return ELane::Attack;
    case EPromptKind::DoublePunch:
    case EPromptKind::HeavyIncoming: return ELane::Heavy;
    }
    return ELane::Defense;
}

inline constexpr double LaneSpacing = 232.;
inline constexpr double RingExtent = 114.;
inline constexpr double MinimumEdgeScale = .65;

// This is visual time only. Volley planning, flight and judgement use their own clocks.
inline constexpr double RingSeconds = 1.50;
inline constexpr double CountInSeconds = 3.;
inline constexpr float BodyRadius = 72.f;
inline constexpr double GlyphMargin = 24.;

inline int32 CountInStep(double Now, double Target)
{
    const double Remaining = Target - Now;
    return Remaining > 0. && Remaining <= CountInSeconds ? FMath::CeilToInt(Remaining) : 0;
}

inline float StartRadius(FVector2D View, float Scale, float Padding, bool bFirstMob = false)
{
    const float Visible = float(FMath::Min(View.X, View.Y)) * (bFirstMob ? .27f : .44f) / Scale;
    return FMath::Min(BodyRadius + FMath::Clamp(Padding, 60.f, 270.f), Visible);
}

struct FManualFrameRange
{
    int32 First, PreviewEnd, CenterEnd;
};

// Retain the first frame crossing a beat even when a frame straddles its whole judgement window.
template<typename TBeats>
FManualFrameRange ManualFrameRange(const TBeats& Beats, double Now, double Lead, double Tail, int32 NextCenter)
{
    const auto Time = [](const auto& Beat) { return Beat.Time; };
    return {FMath::Min(NextCenter, Algo::LowerBoundBy(Beats, Now - Tail, Time)),
        Algo::UpperBoundBy(Beats, Now + Lead, Time), Algo::UpperBoundBy(Beats, Now, Time)};
}

struct FLayout
{
    FVector2D RowCenter;
    double Scale;
    bool bOnBody = false;

    FVector2D Center(ELane Lane) const
    {
        return bOnBody ? RowCenter : RowCenter + FVector2D((int32(Lane) - 1) * LaneSpacing * Scale, 0.);
    }
};

inline FLayout PlaceOnBody(FVector2D View, FVector2D Body, double Scale, const FBox2D& StatusBox)
{
    // Keep the glyph legible at the very edge, but let both outlines clip like
    // the mob guides so that a high or low torso stays at the center.
    const double Edge = GlyphMargin * Scale;
    Body.X = FMath::Clamp(Body.X, Edge, View.X - Edge);
    Body.Y = FMath::Clamp(Body.Y, Edge, View.Y - Edge);
    if (StatusBox.bIsValid && StatusBox.ExpandBy(Edge).IsInside(Body))
        Body.Y = FMath::Min(StatusBox.Max.Y + Edge, View.Y - Edge);
    return {Body, Scale, true};
}

// Submission 1.1 projects into a square centred on the current head pose.
// Extra horizontal pixels on the 1.2 layer are for the status bar alone.
inline constexpr double CuePlaneSpan=1.32;
inline constexpr float MobLimit=.18f;
inline bool ProjectHeadRay(const FVector& Ray, FVector2D View, FVector2D& Pixel)
{
    if (Ray.X<=.1 || Ray.ContainsNaN()) return false;
    Pixel=View*.5+FVector2D(Ray.Y,-Ray.Z)*(View.Y/(Ray.X*CuePlaneSpan));
    return !Pixel.ContainsNaN();
}

inline bool ShowMob(FVector2D P, FVector2D View, bool bPrimary, bool bXR)
{
    if (bXR && bPrimary) return true; // KeepVisible handles the primary target.
    const double Half=.5*(bXR ? View.Y : View.X);
    return FMath::Abs(P.X-.5*View.X)<=Half && P.Y>=0. && P.Y<=View.Y;
}

// Keep the centre independent of the shrinking outer rim. A new target or
// a long frame must reset the filter instead of inheriting the previous aim.
inline FVector2D KeepVisible(FVector2D P, FVector2D View, bool bOpening, double Key,
    double DrawPlatform, FVector2D& CueCenter, double& CueCenterAt, double& CueCenterKey)
{
    const double H=View.Y;
    const double Limit=bOpening ? MobLimit : JXXRInteraction::BossAnchorInset;
    const double Horizontal=bOpening ? MobLimit : JXXRInteraction::BossOuterRatio;
    const double MaxX=FMath::Max(0.,.55*H/CuePlaneSpan-Horizontal*H);
    P.X=FMath::Clamp(P.X,.5*View.X-MaxX,.5*View.X+MaxX);
    P.Y=FMath::Clamp(P.Y,(.228+Limit)*H,(.704-Limit)*H);
    const double Dt=DrawPlatform-CueCenterAt;
    if (Key!=CueCenterKey || Dt<0. || Dt>.12 || CueCenterAt<0.)
        CueCenter=P;
    else
    {
        const FVector2D OffsetPx=P-CueCenter;
        const double ErrorPx=OffsetPx.Size();
        const double Fast=FMath::SmoothStep(3.,40.,ErrorPx);
        const double Alpha=1.-FMath::Exp(-Dt*FMath::Lerp(21.,104.,Fast));
        if(ErrorPx>.45) CueCenter+=OffsetPx*Alpha;
    }
    CueCenterKey=Key;
    CueCenterAt=DrawPlatform;
    return CueCenter;
}

inline FLayout Place(FVector2D View, FVector2D HeadPixel, double Scale, const FBox2D& StatusBox)
{
    constexpr double Rim = RingExtent + 4.;
    constexpr double HalfRow = LaneSpacing + Rim;
    Scale = FMath::Min3(Scale, View.X / (2. * HalfRow), View.Y / (2. * Rim));

    // Keep the single-punch slot on the projected head until even the smallest legible row
    // runs out of space. Offscreen, all three slots dock together at the same screen edge.
    const double EdgeDistance = FMath::Min(HeadPixel.X, View.X - HeadPixel.X);
    Scale = FMath::Clamp(EdgeDistance / HalfRow, Scale * MinimumEdgeScale, Scale);
    const double Side = HalfRow * Scale;
    const double Top = Rim * Scale;
    const double X = FMath::Clamp(HeadPixel.X, Side, View.X - Side);
    double Y = FMath::Clamp(HeadPixel.Y - (RingExtent + 8.) * Scale, Top, View.Y - Top);

    // Route the row below the score panel without ever displacing the center slot horizontally.
    // Begin the vertical adjustment before the outermost rim reaches the panel.
    if (StatusBox.bIsValid)
    {
        const double GapX = FMath::Max(StatusBox.Min.X - (X + Side), (X - Side) - StatusBox.Max.X);
        const double Blend = 1. - FMath::SmoothStep(0., Top, GapX);
        const double ClearY = FMath::Clamp(StatusBox.Max.Y + Top, Y, View.Y - Top);
        Y = FMath::Lerp(Y, ClearY, Blend);
    }
    return {FVector2D(X, Y), Scale};
}
}
