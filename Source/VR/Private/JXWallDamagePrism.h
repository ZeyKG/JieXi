#pragma once

#include "CoreMinimal.h"

class FTexture;
class UCanvas;

namespace JXWallDamagePrism
{
inline constexpr double Duration = .46;
bool Draw(UCanvas& Canvas, const FTexture* Atlas, FVector2D View, double DamageAge, uint32 Seed,
    bool bWriteStraightAlpha = false);
}
