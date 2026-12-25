#pragma once

#include "CoreMinimal.h"

class FTexture;
class UCanvas;

namespace JXCityDamageFX
{
inline constexpr double Duration = .86;
bool Draw(UCanvas& Canvas, const FTexture* FlameAtlas, const FTexture* SmokeAtlas, FVector2D View,
    double DamageAge, uint32 Seed, bool bWriteStraightAlpha);
}
