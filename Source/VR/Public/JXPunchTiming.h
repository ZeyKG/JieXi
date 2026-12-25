#pragma once

#include "CoreMinimal.h"

enum class EJXPunchGrade : uint8 { Miss, Good, Perfect };

struct FJXPunchTiming
{
    static constexpr double DefaultPerfect = .150;
    static constexpr double DefaultGoodEarly = .750;
    static constexpr double DefaultGoodLate = .400;
    static constexpr double Tolerance = .000002;

    double Perfect = DefaultPerfect;
    double Early = DefaultGoodEarly;
    double Late = DefaultGoodLate;

    EJXPunchGrade Grade(double Offset) const
    {
        if (!FMath::IsFinite(Offset) || Offset < -Early - Tolerance || Offset > Late + Tolerance)
            return EJXPunchGrade::Miss;
        return FMath::Abs(Offset) <= Perfect + Tolerance ? EJXPunchGrade::Perfect : EJXPunchGrade::Good;
    }
};
