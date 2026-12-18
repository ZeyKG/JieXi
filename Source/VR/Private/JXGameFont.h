#pragma once

#include "Engine/Font.h"

namespace JXGameFont
{
// The HUD and world-space widgets retain the same imported runtime font.
inline UFont* Load()
{
    return LoadObject<UFont>(nullptr, TEXT("/Game/Slate/Fonts/AaGouChengZhuYi-2_Font.AaGouChengZhuYi-2_Font"));
}
}
