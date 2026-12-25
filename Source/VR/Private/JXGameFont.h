#pragma once

#include "Engine/Font.h"

namespace JXGameFont
{
// HUD, UMG, editor preview and XR widget components all resolve the same
// cooked face. A missing kit is an import error, never a silent legacy face.
inline UFont* Load()
{
    static TWeakObjectPtr<UFont> Face;
    if (UFont* Existing=Face.Get()) return Existing;
    UFont* Style=LoadObject<UFont>(nullptr,TEXT("/Game/BetweenWorlds/UI/Type/F_BWKit.F_BWKit"));
    ensureMsgf(Style,TEXT("Rebuild UI Kit fonts with jx.BakeKitLayers"));
    Face=Style;
    return Style;
}
}
