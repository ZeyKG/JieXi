#pragma once

#include "Misc/ConfigCacheIni.h"

namespace JXCityTrial
{
    inline bool Enabled()
    {
#if WITH_JX_PICO_ROOM_SCENE
        const FString Profile = FConfigCacheIni::GetCustomConfigString();
        return Profile == TEXT("PicoRoom") || Profile == TEXT("PicoTrial");
#elif WITH_EDITOR
        return FParse::Param(FCommandLine::Get(), TEXT("JXCityMeshPreview"));
#else
        return false;
#endif
    }
}
