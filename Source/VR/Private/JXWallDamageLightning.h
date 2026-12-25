#pragma once

#include "CoreMinimal.h"

class UCanvas;

namespace JXWallDamageLightning
{
inline constexpr double Duration = .42;
void Draw(UCanvas& Canvas, FVector2D View, double DamageAge, uint32 Seed, bool bWriteStraightAlpha = false);
}
