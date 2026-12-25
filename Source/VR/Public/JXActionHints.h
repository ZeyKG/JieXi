#pragma once

#include "CoreMinimal.h"

// Presentation only. A round spans the opening wave, all boss phases and
// pause/resume. Seeking or changing the audio voice must not grant more hints.
struct FJXActionHints
{
    enum EKind : uint8 { Single, Pair, Guard, None };
    uint8 Seen = 0;
    EKind Current = None;
    double Started = 0.;

    bool Offer(EKind Kind, double SongTime)
    {
        if (Kind >= None || !FMath::IsFinite(SongTime)) return false;
        const uint8 Bit = uint8(1u << Kind);
        if (Seen & Bit) return false;
        Seen |= Bit;
        Current = Kind;
        Started = SongTime;
        return true;
    }

    float Opacity(double SongTime)
    {
        if (Current == None) return 0.f;
        const double Age = SongTime - Started;
        if (Age < 0. || Age >= 1.20)
        {
            Current = None;
            return 0.f;
        }
        return 1.f - float(FMath::SmoothStep(.98,1.20,Age));
    }
};
