#pragma once

#include "Math/Vector.h"

namespace JXWallBossShape
{
inline constexpr double ShieldAheadCm = 48.;
inline constexpr double ShieldLiftCm = 97.;
inline constexpr double WingRestCm = 29.;
inline constexpr double WingTravelCm = 30.;
inline constexpr double CoreAheadCm = 24.;
inline constexpr double HeavyCoreInsetCm = 9.;
inline constexpr double CoreDiameterCm = 38.;
inline const FVector ShieldMeshScale(.10, 1.16, .95);
inline const FVector WingMeshScale(.10, .58, .95);
inline const FVector HeavyCoreMeshScale(.12, .31, .31);
}
