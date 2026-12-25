#pragma once

#include "CoreMinimal.h"
#include "JXPanelTouch.h"

// The quad and both fingertips use OpenXR tracking space. The contact test
// converts to physical centimetres only after transforming into the quad.
struct FJXTitleTouch
{
    static constexpr double ScaleFactor = 1.3;
    static constexpr double WidthCm = 96. * ScaleFactor;
    static constexpr double HeightCm = 60. * ScaleFactor;
    static constexpr double DistanceCm = JXPanelTouch::PanelDepthCm - 2.;
    static constexpr double PromptV = .80;
    static constexpr double HalfWidthCm = 10. * ScaleFactor;
    static constexpr double HalfHeightCm = 3.25 * ScaleFactor;
    static constexpr double ContactX = -1.;
    static constexpr float ReadyAt = 1.94f;

    struct FFinger
    {
        FVector Position = FVector::ZeroVector;
        bool bValid = false;
        bool bArmed = false;
        bool Sample(const FVector& TipCm, float Dt, bool bReady);
    };

    FTransform Board = FTransform::Identity;
    double UnitsPerCm = 1.;
    FFinger Fingers[2];
    bool bLocated = false;
    bool bPresented = false;
    bool bConsumed = false;
    FVector2D QuadSize() const { return FVector2D(WidthCm, HeightCm) * UnitsPerCm; }
    FVector LocalTip(const FVector& TrackedTip) const
    {
        return Board.InverseTransformPositionNoScale(TrackedTip) / UnitsPerCm
            + FVector(0., 0., (PromptV - .5) * HeightCm);
    }
    bool Update(UObject* Context, float Age, float Dt);
};
