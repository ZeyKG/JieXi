#pragma once

#include "Engine/Font.h"

namespace JXGameFont
{
// The HUD and world-space widgets retain the same imported runtime font.
inline UFont* Load()
{
    return LoadObject<UFont>(nullptr, TEXT("/Game/BetweenWorlds/UI/Type/F_JieXi.F_JieXi"));
}
}
